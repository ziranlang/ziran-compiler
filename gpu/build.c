#include "build.h"
#include "../../zx/runtime.h"
#include <stdio.h>
#include <string.h>

void (*gpu_build_marks)(const char *, size_t, const char *, uint32_t *);

#ifdef ZIRAN_GPU
#include "c99_tokens.h"
#include "shaders/source_marks.h"

static GpuDevice *reader;
static GpuProgram *marks_program;

typedef struct {
  unsigned char *dest;
  const char *text;
  size_t size;
} SourceUpload;

static void prepare_source(void *context) {
  SourceUpload *upload = context;
  memcpy(upload->dest, upload->text, upload->size);
  memset(upload->dest + upload->size, 0, (4 - upload->size % 4) % 4);
}

static void mark_source(const char *text, size_t length, const char *set,
                        uint32_t *out) {
  GpuDevice *gpu = reader;
  if (!marks_program) {
    marks_program = gpu_program(gpu, &gpu_source_marks_shader, NULL, 0);
  }
  uint32_t push[5] = {0};
  for (; *set; set++) {
    unsigned byte = (unsigned char)*set;
    if (byte >= 128) {
      zx_error("source marker must be ASCII");
    }
    push[byte / 32] |= 1u << (byte % 32);
  }

  /* Two disjoint halves share the original 4 MiB staging budget. The CPU
   * fills the next half while Vulkan reads and scans the current one. */
  enum { BATCH = 2 << 20 };

  if (!length) {
    return;
  }
  size_t capacity = length < BATCH ? length : BATCH;
  unsigned char *mapped;
  GpuBuffer *upload = gpu_upload_buffer(
      gpu, length > BATCH ? 2 * BATCH : (capacity + 3) / 4 * 4, &mapped);
  GpuBuffer *input = gpu_buffer(gpu, (capacity + 3) / 4 * 4);
  GpuBuffer *bits = gpu_buffer(gpu, (capacity + 31) / 32 * 4);
  gpu_build_check(gpu);
  size_t offset = 0;
  prepare_source(&(SourceUpload){mapped, text, capacity});
  while (length) {
    uint32_t size = length < BATCH ? (uint32_t)length : BATCH;
    uint32_t words = (size + 31) / 32;
    push[4] = size;
    gpu_stage(gpu, "copy in");
    gpu_copy(gpu, upload, offset, input, 0, (size + 3) / 4 * 4);
    gpu_stage(gpu, "source marks");
    gpu_dispatch(gpu, marks_program, (GpuBuffer *[]){input, bits}, 2, push, sizeof push,
                 (words + 63) / 64);
    gpu_read(gpu, bits, 0, out, words * sizeof *out);
    text += size;
    length -= size;
    out += words;
    if (length) {
      offset = BATCH - offset;
      SourceUpload next = {mapped + offset, text, length < BATCH ? length : BATCH};
      gpu_submit_with(gpu, prepare_source, &next);
    } else {
      gpu_submit(gpu);
    }
    gpu_build_check(gpu);
  }
  gpu_release(gpu, upload);
  gpu_release(gpu, input);
  gpu_release(gpu, bits);
}

GpuDevice *gpu_build_open(int splits_c) {
  char reason[GPU_REASON];
  GpuDevice *gpu = gpu_open(NULL, reason);
  if (!gpu) {
    zx_error("--gpu cannot be used: %s", reason);
  }
  if (splits_c) {
    c99_gpu_start(gpu);
    reader = gpu;
    gpu_build_marks = mark_source;
  }
  return gpu;
}

void gpu_build_check(const GpuDevice *gpu) {
  if (gpu && gpu_error(gpu)) {
    zx_error("--gpu failed: %s", gpu_error(gpu));
  }
}

/* The device's own stages; every other one is a stage of the build. */
static int is_overhead(const char *name) {
  static const char *const names[] = {"open", "programs", "copy in", "copy out",
                                      "wait"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(name, names[i])) {
      return 1;
    }
  }
  return 0;
}

void gpu_build_finish(GpuDevice *gpu) {
  if (!gpu) {
    return;
  }
  gpu_build_check(gpu);
  size_t count;
  const GpuTiming *timings = gpu_timings(gpu, &count);
  int stages = 0;
  for (size_t i = 0; i < count; i++) {
    stages += !is_overhead(timings[i].name);
  }
  fprintf(stderr, "gpu: %s\n", gpu_info(gpu)->name);
  c99_gpu_finish();
  gpu_build_marks = NULL;
  marks_program = NULL;
  reader = NULL;
  if (!stages) {
    fputs("gpu: no stage of this build used the GPU\n", stderr);
  }
  /* The stages of the build first, then what using the GPU cost. */
  for (int overhead = 0; overhead < 2; overhead++) {
    for (size_t i = 0; i < count; i++) {
      if (is_overhead(timings[i].name) == overhead) {
        fprintf(stderr, "gpu: %-20s %9.2f ms on the GPU, %9.2f ms on the processor\n",
                timings[i].name, (double)timings[i].gpu_ns / 1e6,
                (double)timings[i].host_ns / 1e6);
      }
    }
  }
  gpu_close(gpu);
}
#else
GpuDevice *gpu_build_open(int splits_c) {
  (void)splits_c;
  zx_error("--gpu cannot be used: it needs ziran-compile for Linux");
  return NULL;
}

void gpu_build_check(const GpuDevice *gpu) {
  (void)gpu;
}

void gpu_build_finish(GpuDevice *gpu) {
  (void)gpu;
}
#endif
