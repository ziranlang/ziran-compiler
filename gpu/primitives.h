#ifndef ZIRAN_GPU_PRIMITIVES_H
#define ZIRAN_GPU_PRIMITIVES_H
#include "device.h"

/* Prefix sum, compaction and sorting of 32-bit words on the GPU. Like the other steps
 * of device.h they are only recorded, run at gpu_submit and see the finished memory of
 * the steps before them. They share scratch memory, so never record them between
 * gpu_together(gpu, 1) and gpu_together(gpu, 0). */
typedef struct GpuPrimitives GpuPrimitives;

/* Prepares each shader at its first use. Returns NULL when the device has failed. */
GpuPrimitives *gpu_primitives(GpuDevice *);
void gpu_primitives_free(GpuPrimitives *);

/* How many items a step takes. `most` alone when `buffer` is NULL. Otherwise an earlier
 * step has written the number into the word at `offset` of `buffer`, and items past
 * `most` do not count. The work grows with `most`, so keep it close. */
typedef struct {
  uint32_t most;
  GpuBuffer *buffer;
  size_t offset;
} GpuCount;

/* Replaces every word by the sum of the words before it, modulo 2^32, and writes the
 * sum of all words into the word after the last. `values` holds count.most + 1 words.
 */
void gpu_scan(GpuPrimitives *, GpuBuffer *values, GpuCount count);

/* Writes the items i with keep[i] != 0 to the front of `kept`, in their order, and
 * their number into the word at `total_offset` of `total`. The item is values[i], or i
 * itself when `values` is NULL. `kept` must be another buffer than `keep` and `values`.
 * The words after the last item written keep what they held. */
void gpu_compact(GpuPrimitives *, GpuBuffer *keep, GpuBuffer *values, GpuCount count,
                 GpuBuffer *kept, GpuBuffer *total, size_t total_offset);

/* Sorts `keys` ascending by their `bits` bits from bit `first` on, and moves `values`
 * along unless it is NULL. Items with equal bits keep their order. Every four bits cost
 * one pass over the data, so ask only for the bits that differ. */
void gpu_sort(GpuPrimitives *, GpuBuffer *keys, GpuBuffer *values, GpuCount count,
              uint32_t first, uint32_t bits);
#endif
