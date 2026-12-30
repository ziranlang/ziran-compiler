#ifndef ZIRAN_GPU_BUILD_H
#define ZIRAN_GPU_BUILD_H
#include "device.h"

/* What `ziran build --gpu` does outside its stages. */

/* Opens the GPU, or stops the build and says why there is none. */
GpuDevice *gpu_build_open(void);
/* Stops the build when the GPU has failed, so that nothing is written from its results.
 * Every stage calls this before it hands its results on. Does nothing without a GPU. */
void gpu_build_check(const GpuDevice *);
/* Checks once more, says on standard error which stages ran on the GPU and how long
 * they took, and closes it. Does nothing without a GPU. */
void gpu_build_finish(GpuDevice *);
#endif
