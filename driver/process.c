#define _GNU_SOURCE
#include "driver.h"
#include "../codegen/encode.h"
#include "../core/profile.h"
#include "packages/packages.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "../../platform/process.h"
#include <unistd.h>
#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#endif
#include "../../platform/compat.h"

void driver_argument(Driver *d, const char *arg) {
  if (d->count + 1 >= d->capacity) {
    d->capacity = d->capacity ? d->capacity * 2 : 64;
    d->args = realloc(d->args, d->capacity * sizeof *d->args);
    if (!d->args) {
      zx_error("out of memory");
    }
  }
  d->args[d->count++] = (char *)arg;
  d->args[d->count] = NULL;
}

#ifdef _WIN32
static int build_group(void) {
  return 0;
}
#else
static void close_descriptors(int first) {
#ifdef __linux__
  if (!close_range((unsigned)first, ~0U, 0)) {
    return;
  }
#endif
  for (int fd = first, end = getdtablesize(); fd < end; fd++) {
    close(fd);
  }
}

/* Leads the group of all build tools. The pipe closes when the compiler ends
 * in any way, SIGKILL and exec included. A tool still running then belongs to a
 * stopped build and must not go on writing. */
static void watch_compiler(int alive) {
  setpgid(0, 0);
  int input = dup2(alive, STDIN_FILENO);
  close_descriptors(1);
  char byte;
  ssize_t n;
  do {
    n = read(input, &byte, 1);
  } while (n < 0 && errno == EINTR);
  kill(0, SIGKILL);
  _exit(0);
}

/* The watcher is not a child of the compiler: `ziran run` replaces the
 * compiler with the program, which must not find a child it never started. */
static int build_group(void) {
  static pid_t group;
  if (group) {
    return group;
  }
  int alive[2], report[2];
  if (pipe2(alive, O_CLOEXEC) || pipe2(report, O_CLOEXEC)) {
    zx_error("cannot watch build tools: %s", strerror(errno));
  }
  pid_t starter = fork();
  if (starter < 0) {
    zx_error("cannot watch build tools: %s", strerror(errno));
  }
  if (!starter) {
    pid_t watcher = fork();
    if (!watcher) {
      setpgid(0, 0);
      pid_t self = getpid();
      if (write(report[1], &self, sizeof self) != sizeof self) {
        _exit(1);
      }
      close(alive[1]);
      watch_compiler(alive[0]);
    }
    _exit(watcher < 0);
  }
  close(report[1]);
  close(alive[0]);
  pid_t watcher = 0;
  ssize_t n;
  do {
    n = read(report[0], &watcher, sizeof watcher);
  } while (n < 0 && errno == EINTR);
  close(report[0]);
  while (waitpid(starter, NULL, 0) < 0 && errno == EINTR) {
  }
  if (n != sizeof watcher) {
    zx_error("cannot watch build tools");
  }
  /* alive[1] stays open until this process ends. */
  return group = watcher;
}
#endif

static ZiranProcessResult command(Driver *d, int capture, const char *const *env) {
  ZiranProcess process = {.argv = (const char *const *)d->args,
                          .capture_output = capture,
                          .environment = env,
                          .group = build_group()};
  ZiranProcessResult result;
  if (ziran_process_run(&process, &result)) {
    zx_error("cannot start %s: %s", d->args[0], strerror(errno));
  }
  d->count = 0;
  return result;
}

int driver_cache_status(Driver *d) {
  const char *env[] = {d->cache_lease_env, NULL};
  ZiranProcessResult result = command(d, 0, d->cache_lease_env ? env : NULL);
  free(result.output);
  return result.status;
}

int driver_run_status(Driver *d) {
  ZiranProcessResult result = command(d, 0, NULL);
  free(result.output);
  return result.status;
}

void driver_run(Driver *d) {
  int status = driver_run_status(d);
  if (status) {
    zx_error("%s exited with status %d", d->args[0], status);
  }
}

char *driver_capture(Driver *d) {
  ZiranProcessResult result = command(d, 1, NULL);
  if (result.status) {
    free(result.output);
    zx_error("%s exited with status %d", d->args[0], result.status);
  }
  char *text = source_text(&d->arena, result.output, result.length);
  free(result.output);
  return text;
}

char *driver_path(Driver *d, const char *directory, const char *name) {
  char *path = host_absolute(name) ? source_text(&d->arena, name, strlen(name))
                                   : package_path(&d->arena, directory, name);
  host_normalize(path);
  return path;
}

char *driver_read(Driver *d, const char *file, size_t *length) {
  FILE *in = host_fopen(file, "rb");
  if (!in) {
    zx_error("cannot read %s", file);
  }
  if (fseek(in, 0, SEEK_END) || ftell(in) < 0) {
    zx_error("cannot size %s", file);
  }
  long n = ftell(in);
  rewind(in);
  char *out = source_alloc(&d->arena, n + 1);
  if (fread(out, 1, n, in) != (size_t)n || fclose(in)) {
    zx_error("cannot read %s", file);
  }
  if (length) {
    *length = n;
  }
  return out;
}

void driver_directory(const char *path) {
  char *copy = strdup(path);
  if (!copy) {
    zx_error("out of memory");
  }
  if (host_parent(copy) && host_mkdirs(copy)) {
    zx_error("cannot create %s: %s", copy, strerror(errno));
  }
  free(copy);
}

CompilerImage driver_encode_zx01(Driver *d) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "encode", NULL);
  ZxValue android = package_android_entries(d->runtime, &d->arena, d->sdk_lock);
  CompilerImage image = zx_encode_graph(&d->runtime->program, d->runtime, android);
  compiler_profile_count("image.bytes", image.length);
  compiler_profile_leave(&phase);
  return image;
}

/* Other builds may read the image at any time: they find the previous one or
 * the finished one, never a part. A device or pipe is written in place. */
typedef struct {
  char *temporary, *resolved;
  const char *target;
  int unchanged;
} StagedOutput;

#ifndef _WIN32
/* Replacing identical images and type views forces filesystem work and
 * wakes downstream watchers. Compare the actual bytes, including embedded
 * zeros. Never follow a link or block reading a pipe swapped into place. */
static int output_matches(const DriverOutput *output, const HostFileInfo *info) {
  int fd = open(output->file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) {
    return 0;
  }
  struct stat st;
  int same = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
             st.st_dev == info->device && st.st_ino == info->inode &&
             (uint64_t)st.st_size == output->length;
  unsigned char buf[16384];
  size_t offset = 0;
  while (same && offset < output->length) {
    size_t left = output->length - offset;
    ssize_t n = read(fd, buf, left < sizeof buf ? left : sizeof buf);
    if (n <= 0 ||
        memcmp(buf, (const unsigned char *)output->data + offset, (size_t)n)) {
      same = 0;
      break;
    }
    offset += (size_t)n;
  }
  close(fd);
  HostFileInfo after;
  return same && !host_stat(output->file, 0, &after) && after.kind == HOST_FILE &&
         after.device == info->device && after.inode == info->inode &&
         after.size == info->size && after.changed_ns == info->changed_ns;
}
#endif

/* Write OUTPUT next to its destination. A device or pipe has no neighbour. */
static int stage_output(const DriverOutput *output, StagedOutput *staged) {
  HostFileInfo info;
  int exists = !host_stat(output->file, 1, &info);
  if (exists && info.kind == HOST_DIRECTORY) {
    errno = EISDIR;
    return -1;
  }
  if (exists && info.kind != HOST_FILE) {
    return 0;
  }
#ifndef _WIN32
  if (exists && info.size == output->length && output_matches(output, &info)) {
    staged->unchanged = 1;
    return 0;
  }
#endif
  /* Replace the target of a symbolic link, not the link. */
  staged->resolved = exists ? host_realpath(output->file) : NULL;
  staged->target = staged->resolved ? staged->resolved : output->file;
  size_t size = strlen(staged->target) + sizeof ".XXXXXX";
  staged->temporary = malloc(size);
  if (!staged->temporary) {
    zx_error("out of memory");
  }
  snprintf(staged->temporary, size, "%s.XXXXXX", staged->target);
  FILE *out = host_temp_file(staged->temporary);
  if (!out) {
    free(staged->temporary);
    staged->temporary = NULL;
    return -1;
  }
  int failed = fwrite(output->data, 1, output->length, out) != output->length;
#ifndef _WIN32
  /* Temporary files are private. Use the permissions of an ordinary write. */
  struct stat mode;
  mode_t mask = umask(0);
  umask(mask);
  failed |= fchmod(fileno(out), exists && !stat(staged->target, &mode)
                                    ? mode.st_mode & 07777
                                    : (mode_t)(0666 & ~mask));
#endif
  failed |= fclose(out);
  return failed ? -1 : 0;
}

/* Replace all outputs, or none when one of them cannot be written. */
void driver_publish(const DriverOutput *outputs, size_t count) {
  CompilerProfile phase;
  compiler_profile_enter(&phase, "publish", NULL);
  StagedOutput *staged = calloc(count, sizeof *staged);
  if (!staged) {
    zx_error("out of memory");
  }
  size_t failed = count;
  for (size_t i = 0; i < count && failed == count; i++) {
    driver_directory(outputs[i].file);
    if (stage_output(&outputs[i], &staged[i])) {
      failed = i;
    }
  }
  int error = errno;
  for (size_t i = 0; i < count && failed == count; i++) {
    if (staged[i].unchanged) {
      continue;
    }
    if (staged[i].temporary) {
      failed = host_rename(staged[i].temporary, staged[i].target) ? i : count;
    } else {
      FILE *out = host_fopen(outputs[i].file, "wb");
      int written = out && fwrite(outputs[i].data, 1, outputs[i].length, out) ==
                               outputs[i].length;
      failed = (out && fclose(out)) || !written ? i : count;
    }
    error = errno;
  }
  for (size_t i = 0; i < count; i++) {
    if (failed < count && staged[i].temporary) {
      host_unlink(staged[i].temporary);
    }
    free(staged[i].temporary);
    free(staged[i].resolved);
  }
  free(staged);
  if (failed < count) {
    zx_error("cannot write %s: %s", outputs[failed].file, strerror(error));
  }
  compiler_profile_leave(&phase);
}

void driver_publish_image(const char *file, CompilerImage image) {
  driver_publish(&(DriverOutput){file, image.data, image.length}, 1);
}

void driver_write_image(const ZxProgram *p, const char *file) {
  CompilerImage image = zx_encode_graph(p, NULL, zx_void());
  driver_publish_image(file, image);
  free(image.data);
}

/* Find ownership even for standalone modules without package dependencies. */
const char *driver_project(Driver *d, const char *directory) {
  char *resolved = host_realpath(directory);
  if (!resolved) {
    zx_error("cannot resolve project directory %s", directory);
  }
  char *path = source_text(&d->arena, resolved, strlen(resolved));
  free(resolved);
  const char *original = source_text(&d->arena, path, strlen(path));
  for (;;) {
    if (host_exists(driver_path(d, path, "ziran.toml")) ||
        host_exists(driver_path(d, path, ".git"))) {
      return path;
    }
    if (!host_parent(path)) {
      return original;
    }
  }
}

/* Driver scratch survives arena disposal and fatal diagnostic exits. Track
 * only directories this process successfully created, never an output path. */
typedef struct BuildScratch {
  struct BuildScratch *next;
  /* Open descriptor with a shared lock. Direct child processes inherit it. */
  int held;
  char path[];
} BuildScratch;

static BuildScratch *build_scratch;
static int scratch_cleanup_registered;

/* Each build works in its own folder and holds a lock on it. */
#define SCRATCH_PREFIX "build-"

#ifndef _WIN32
static int same_directory(int fd, const char *path) {
  struct stat held, named;
  return !fstat(fd, &held) && !lstat(path, &named) && held.st_dev == named.st_dev &&
         held.st_ino == named.st_ino;
}

/* Remove what stopped builds left behind. A folder whose lock is taken still
 * belongs to a living compiler or build tool. */
static void remove_stale_scratch(Driver *d, const char *directory) {
  DIR *stream = opendir(directory);
  if (!stream) {
    return;
  }
  struct dirent *entry;
  while ((entry = readdir(stream))) {
    if (strncmp(entry->d_name, SCRATCH_PREFIX, sizeof SCRATCH_PREFIX - 1)) {
      continue;
    }
    const char *path = driver_path(d, directory, entry->d_name);
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
      continue;
    }
    if (!flock(fd, LOCK_EX | LOCK_NB) && same_directory(fd, path)) {
      host_remove_tree(path);
    }
    close(fd);
  }
  closedir(stream);
}
#endif

/* Returns the descriptor which holds the folder, or -1 when another build
 * removed it before the lock was taken. */
static int hold_scratch(const char *path) {
#ifdef _WIN32
  (void)path;
  return 0;
#else
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
  if (fd < 0) {
    if (errno == ENOENT) {
      return -1;
    }
    zx_error("cannot open build cache %s: %s", path, strerror(errno));
  }
  int locked;
  while ((locked = flock(fd, LOCK_SH)) && errno == EINTR) {
  }
  if (locked) {
    zx_error("cannot lock build cache %s: %s", path, strerror(errno));
  }
  if (!same_directory(fd, path)) {
    close(fd);
    return -1;
  }
  return fd;
#endif
}

static void release_scratch(BuildScratch *scratch) {
#ifndef _WIN32
  close(scratch->held);
#endif
  free(scratch);
}

static void remove_build_scratch(void) {
  while (build_scratch) {
    BuildScratch *scratch = build_scratch;
    build_scratch = scratch->next;
    if (host_remove_tree(scratch->path)) {
      fprintf(stderr, "cannot remove build path %s: %s\n", scratch->path,
              strerror(errno));
    }
    release_scratch(scratch);
  }
}

void driver_remove_build(const char *path) {
  if (host_remove_tree(path)) {
    zx_error("cannot remove build path %s: %s", path, strerror(errno));
  }
  BuildScratch **link = &build_scratch;
  while (*link) {
    BuildScratch *scratch = *link;
    if (!strcmp(scratch->path, path)) {
      *link = scratch->next;
      release_scratch(scratch);
      break;
    }
    link = &scratch->next;
  }
}

char *driver_build_scratch(Driver *d) {
  const char *project = d->project_root ? d->project_root : d->root;
  const char *cache = package_project_cache(&d->arena, project);
  const char *directory = driver_path(d, cache, "build");
  char *scratch = driver_path(d, directory, SCRATCH_PREFIX "XXXXXX");
  driver_directory(scratch);
#ifndef _WIN32
  remove_stale_scratch(d, directory);
#endif
  if (!scratch_cleanup_registered) {
    if (atexit(remove_build_scratch)) {
      zx_error("cannot register build cleanup");
    }
    scratch_cleanup_registered = 1;
  }
  BuildScratch *owned = malloc(sizeof *owned + strlen(scratch) + 1);
  if (!owned) {
    zx_error("out of memory");
  }
  size_t stem = strlen(scratch) - strlen("XXXXXX");
  do {
    strcpy(scratch + stem, "XXXXXX");
    if (host_temp_dir(scratch)) {
      free(owned);
      zx_error("cannot create build cache %s: %s", scratch, strerror(errno));
    }
  } while ((owned->held = hold_scratch(scratch)) < 0);
  strcpy(owned->path, scratch);
  owned->next = build_scratch;
  build_scratch = owned;
  return scratch;
}
