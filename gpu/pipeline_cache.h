/* Vulkan owns the cached program format. Keep one bounded entry per shader and
 * specialization so concurrent builds never overwrite other shaders. Only the
 * current user may supply driver data. The driver also checks its own keys. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
  char path[PATH_MAX];
  int loaded;
} PipelineFile;

enum { PIPELINE_LIMIT = 16 * 1024 * 1024 };

static uint64_t pipeline_hash(uint64_t hash, const void *bytes, size_t size) {
  const unsigned char *p = bytes;
  for (size_t i = 0; i < size; i++) {
    hash = (hash ^ p[i]) * UINT64_C(1099511628211);
  }
  return hash;
}

static void pipeline_path(GpuDevice *d, PipelineFile *file, const GpuShader *shader,
                          const uint32_t *constants, uint32_t count) {
  /* Isolated SDK builds vary XDG_CACHE_HOME. Share only device programs. */
  const char *base = getenv("ZIRAN_GPU_CACHE_HOME");
  if (!base) {
    base = getenv("HOME");
  }
  if (!base || *base != '/') {
    return;
  }
  char dir[PATH_MAX];
  int written = snprintf(dir, sizeof dir, "%s/%sziran-vulkan", base,
                         getenv("ZIRAN_GPU_CACHE_HOME") ? "" : ".cache/");
  struct stat st;
  if (written < 0 || (size_t)written >= sizeof dir ||
      (mkdir(dir, 0700) && errno != EEXIST) || lstat(dir, &st) ||
      !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077)) {
    return;
  }
  VkPhysicalDeviceProperties props;
  d->vkGetPhysicalDeviceProperties(d->physical, &props);
  uint32_t key[] = {props.vendorID,       props.deviceID,   props.driverVersion,
                    d->subgroup_required, sizeof(void *),   shader->buffers,
                    shader->push_bytes,   shader->subgroups};
  uint64_t hash = pipeline_hash(UINT64_C(14695981039346656037), key, sizeof key);
  hash = pipeline_hash(hash, props.pipelineCacheUUID, sizeof props.pipelineCacheUUID);
  hash = pipeline_hash(hash, shader->words, shader->word_count * sizeof(uint32_t));
  hash = pipeline_hash(hash, constants, count * sizeof(uint32_t));
  written = snprintf(file->path, sizeof file->path, "%s/%016llx.bin", dir,
                     (unsigned long long)hash);
  if (written < 0 || (size_t)written >= sizeof file->path) {
    file->path[0] = 0;
  }
}

static VkPipelineCache pipeline_open(GpuDevice *d, PipelineFile *file,
                                     const GpuShader *shader, const uint32_t *constants,
                                     uint32_t count) {
  pipeline_path(d, file, shader, constants, count);
  VkPipelineCacheCreateInfo info = {.sType =
                                        VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  int fd = *file->path
               ? open(file->path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)
               : -1;
  void *bytes = NULL;
  if (fd >= 0) {
    struct stat st;
    uint64_t stored;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
        !(st.st_mode & 077) && st.st_size >= 40 && st.st_size <= PIPELINE_LIMIT + 8) {
      size_t size = (size_t)st.st_size - sizeof stored;
      bytes = malloc(size);
      if (bytes && read(fd, &stored, sizeof stored) == sizeof stored &&
          read(fd, bytes, size) == (ssize_t)size &&
          stored == pipeline_hash(0, bytes, size)) {
        info.pInitialData = bytes;
        info.initialDataSize = size;
        file->loaded = 1;
      }
    }
    close(fd);
  }
  VkPipelineCache cache = 0;
  int ok = check(d, d->vkCreatePipelineCache(d->device, &info, NULL, &cache),
                 "create shader cache");
  free(bytes);
  return ok ? cache : 0;
}

static void pipeline_close(GpuDevice *d, const PipelineFile *file,
                           VkPipelineCache cache) {
  size_t size = 0;
  if (!d->failed && !file->loaded && *file->path &&
      d->vkGetPipelineCacheData(d->device, cache, &size, NULL) == VK_SUCCESS &&
      size > 32 && size <= PIPELINE_LIMIT) {
    void *bytes = malloc(size);
    if (bytes &&
        d->vkGetPipelineCacheData(d->device, cache, &size, bytes) == VK_SUCCESS) {
      char stage[PATH_MAX + 8];
      snprintf(stage, sizeof stage, "%s.XXXXXX", file->path);
      int fd = mkstemp(stage);
      if (fd >= 0) {
        uint64_t hash = pipeline_hash(0, bytes, size);
        int ok = write(fd, &hash, sizeof hash) == sizeof hash &&
                 write(fd, bytes, size) == (ssize_t)size;
        if (close(fd) || !ok || rename(stage, file->path)) {
          unlink(stage);
        }
      }
    }
    free(bytes);
  }
  d->vkDestroyPipelineCache(d->device, cache, NULL);
}
