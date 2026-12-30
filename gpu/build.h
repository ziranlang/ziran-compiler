#ifndef ZIRAN_GPU_BUILD_H
#define ZIRAN_GPU_BUILD_H
#include "device.h"

/* What `ziran build --gpu` and `ziran cc --gpu` do outside their stages. */

/* Opens the GPU, or stops the build and says why there is none. With SPLITS_C, the C
 * reader has it split large files into tokens, which only one thread may do. */
GpuDevice *gpu_build_open(int splits_c);
/* Set on the source-reading thread during GPU builds. One bit per byte that
 * belongs to the requested ASCII set, starting at the low bit of each word. */
extern void (*gpu_build_marks)(const char *, size_t, const char *, uint32_t *);
/* Stops the build when the GPU has failed, so that nothing is written from its results.
 * Every stage calls this before it hands its results on. Does nothing without a GPU. */
void gpu_build_check(const GpuDevice *);
/* Checks once more, says on standard error which stages ran on the GPU and how long
 * they took, and closes it. Does nothing without a GPU. */
void gpu_build_finish(GpuDevice *);
#endif
