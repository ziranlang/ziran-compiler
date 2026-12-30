#include "build.h"
#include "../../zx/runtime.h"
#include <stdio.h>
#include <string.h>

#ifdef ZIRAN_GPU
#include "c99_tokens.h"

GpuDevice *gpu_build_open(int splits_c) {
  char reason[GPU_REASON];
  GpuDevice *gpu = gpu_open(NULL, reason);
  if (!gpu) {
    zx_error("--gpu cannot be used: %s", reason);
  }
  if (splits_c) {
    c99_gpu_start(gpu);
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
  if (!stages) {
    fputs("gpu: no stage of this build used the GPU, so the processor did all of it\n",
          stderr);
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
#ifdef __FTLC__
  zx_error(
      "--gpu cannot be used: FTLC built this ziran-compile, and its programs cannot "
      "load the Vulkan library; build it again with make FTLC=0");
#else
  zx_error("--gpu cannot be used: it needs ziran-compile for Linux");
#endif
  return NULL;
}

void gpu_build_check(const GpuDevice *gpu) {
  (void)gpu;
}

void gpu_build_finish(GpuDevice *gpu) {
  (void)gpu;
}
#endif
