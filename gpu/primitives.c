#include "primitives.h"
#ifdef ZIRAN_GPU
#include "shaders/compact.h"
#include "shaders/scan.h"
#include "shaders/scan_blocks.h"
#include "shaders/sort_count.h"
#include "shaders/sort_move.h"
#include <stdlib.h>

enum {
  BLOCK = 1024, /* items of one workgroup, as in shaders/blocks.glsl */
  DIGIT_BITS = 4,
  DIGITS = 1 << DIGIT_BITS,
  LEVELS = 5 /* sums of sums that 2^32 items need */
};

static const uint32_t NO_BUFFER = UINT32_MAX;

/* A program of a shader with its one setting off and on. */
typedef struct {
  GpuProgram *variant[2];
} Programs;

struct GpuPrimitives {
  GpuDevice *device;
  Programs scan_blocks, scan, compact, sort_count, sort_move;
  GpuBuffer *sums;          /* of scans, and the digit table of a sort */
  GpuBuffer *keys, *values; /* where a sort moves items to */
};

GpuPrimitives *gpu_primitives(GpuDevice *device) {
  if (gpu_error(device)) {
    return NULL;
  }
  GpuPrimitives *p = calloc(1, sizeof *p);
  if (!p) {
    gpu_fail(device, "this computer has no memory left");
    return NULL;
  }
  p->device = device;
  return p;
}

void gpu_primitives_free(GpuPrimitives *p) {
  if (p) {
    gpu_release(p->device, p->sums);
    gpu_release(p->device, p->keys);
    gpu_release(p->device, p->values);
    free(p);
  }
}

static GpuProgram *program(GpuPrimitives *p, Programs *programs,
                           const GpuShader *shader, uint32_t setting) {
  if (!programs->variant[setting]) {
    programs->variant[setting] = gpu_program(p->device, shader, &setting, 1);
  }
  return programs->variant[setting];
}

/* Makes a scratch buffer at least this large. The steps recorded so far keep the old
 * one. */
static GpuBuffer *scratch(GpuPrimitives *p, GpuBuffer **buffer, size_t words) {
  if (!*buffer || gpu_buffer_bytes(*buffer) < words * 4) {
    size_t larger = gpu_buffer_bytes(*buffer) * 2;
    size_t most = gpu_info(p->device)->buffer_bytes / 4 * 4;
    gpu_release(p->device, *buffer);
    larger = larger > most ? most : larger;
    *buffer = gpu_buffer(p->device, larger > words * 4 ? larger : words * 4);
  }
  return *buffer;
}

static uint32_t blocks(uint64_t items) {
  return (uint32_t)((items + BLOCK - 1) / BLOCK);
}

/* The words that the sums of a scan over `items` words and their total take. */
static size_t sum_words(uint32_t items) {
  size_t words = 0;
  for (uint32_t count = blocks((uint64_t)items + 1); count > 1;
       count = blocks((uint64_t)count + 1)) {
    words += (size_t)count + 1;
  }
  return words;
}

static uint32_t count_at(GpuCount count) {
  return count.buffer ? (uint32_t)(count.offset / 4) : NO_BUFFER;
}

/* Returns whether a step can start, and names a mistake of the caller. */
static int usable(GpuPrimitives *p, const char *name, GpuBuffer *b, size_t words) {
  if (!p || gpu_error(p->device)) {
    return 0;
  }
  if (gpu_buffer_bytes(b) / 4 < words) {
    gpu_fail(p->device, "%s needs a buffer of %zu words and gets %zu", name, words,
             gpu_buffer_bytes(b) / 4);
    return 0;
  }
  return 1;
}

static void sum_blocks(GpuPrimitives *p, GpuBuffer *values, uint32_t values_at,
                       GpuCount count, uint32_t groups, uint32_t sums_at, int kept) {
  GpuBuffer *buffers[] = {values, p->sums, count.buffer ? count.buffer : values};
  uint32_t push[] = {count.most, count_at(count), values_at, sums_at};
  gpu_dispatch(p->device,
               program(p, &p->scan_blocks, &gpu_scan_blocks_shader, (uint32_t)kept),
               buffers, 3, push, sizeof push, groups);
}

/* Scans the words from `values_at` on. p->sums is free from `free_at` on. */
static void scan_at(GpuPrimitives *p, GpuBuffer *values, uint32_t values_at,
                    GpuCount count, uint32_t free_at) {
  uint32_t groups = blocks((uint64_t)count.most + 1), sums_at = NO_BUFFER;
  if (groups > 1) {
    sums_at = free_at;
    sum_blocks(p, values, values_at, count, groups, sums_at, 0);
    scan_at(p, p->sums, sums_at, (GpuCount){.most = groups}, free_at + groups + 1);
  }
  GpuBuffer *buffers[] = {values, p->sums, count.buffer ? count.buffer : values};
  uint32_t push[] = {count.most, count_at(count), values_at, sums_at};
  gpu_dispatch(p->device, program(p, &p->scan, &gpu_scan_shader, 0), buffers, 3, push,
               sizeof push, groups);
}

void gpu_scan(GpuPrimitives *p, GpuBuffer *values, GpuCount count) {
  if (usable(p, "gpu_scan", values, (size_t)count.most + 1) &&
      scratch(p, &p->sums, sum_words(count.most))) {
    scan_at(p, values, 0, count, 0);
  }
}

void gpu_compact(GpuPrimitives *p, GpuBuffer *keep, GpuBuffer *values, GpuCount count,
                 GpuBuffer *kept, GpuBuffer *total, size_t total_offset) {
  if (!usable(p, "gpu_compact", keep, count.most) ||
      (values && !usable(p, "gpu_compact", values, count.most)) ||
      !usable(p, "gpu_compact", total, total_offset / 4 + 1)) {
    return;
  }
  if (kept == keep || kept == values) {
    gpu_fail(p->device, "gpu_compact cannot write over its own input");
    return;
  }
  uint32_t groups = blocks(count.most);
  if (!groups) {
    gpu_fill(p->device, total, total_offset, 4, 0);
    return;
  }
  if (!scratch(p, &p->sums, (size_t)groups + 1 + sum_words(groups))) {
    return;
  }
  sum_blocks(p, keep, 0, count, groups, 0, 1);
  scan_at(p, p->sums, 0, (GpuCount){.most = groups}, groups + 1);
  GpuBuffer *buffers[] = {keep, values ? values : keep, p->sums,
                          count.buffer ? count.buffer : keep, kept};
  uint32_t push[] = {count.most, count_at(count), 0};
  gpu_dispatch(p->device, program(p, &p->compact, &gpu_compact_shader, !values),
               buffers, 5, push, sizeof push, groups);
  gpu_copy(p->device, p->sums, (size_t)groups * 4, total, total_offset, 4);
}

void gpu_sort(GpuPrimitives *p, GpuBuffer *keys, GpuBuffer *values, GpuCount count,
              uint32_t first, uint32_t bits) {
  if (!usable(p, "gpu_sort", keys, count.most) ||
      (values && !usable(p, "gpu_sort", values, count.most))) {
    return;
  }
  if (first > 32 || bits > 32 - first) {
    gpu_fail(p->device, "gpu_sort cannot sort by bits %u to %u of a word", first,
             first + bits);
    return;
  }
  uint32_t groups = blocks(count.most);
  if (!groups || !bits) {
    return;
  }
  uint32_t cells = groups * DIGITS;
  if (!scratch(p, &p->sums, (size_t)cells + 1 + sum_words(cells)) ||
      !scratch(p, &p->keys, count.most) ||
      (values && !scratch(p, &p->values, count.most))) {
    return;
  }
  GpuBuffer *from[] = {keys, values ? values : keys};
  GpuBuffer *to[] = {p->keys, values ? p->values : p->keys};
  for (uint32_t done = 0; done < bits; done += DIGIT_BITS) {
    uint32_t left = bits - done;
    uint32_t push[] = {
        count.most, count_at(count), 0,
        groups,     first + done,    left < DIGIT_BITS ? (1u << left) - 1 : DIGITS - 1};
    GpuBuffer *number = count.buffer ? count.buffer : from[0];
    GpuBuffer *counting[] = {from[0], p->sums, number};
    gpu_dispatch(p->device, program(p, &p->sort_count, &gpu_sort_count_shader, 0),
                 counting, 3, push, sizeof push, groups);
    scan_at(p, p->sums, 0, (GpuCount){.most = cells}, cells + 1);
    GpuBuffer *moving[] = {from[0], from[1], p->sums, number, to[0], to[1]};
    gpu_dispatch(p->device,
                 program(p, &p->sort_move, &gpu_sort_move_shader, values != NULL),
                 moving, 6, push, sizeof push, groups);
    for (int i = 0; i < 2; i++) {
      GpuBuffer *other = from[i];
      from[i] = to[i];
      to[i] = other;
    }
  }
  if (from[0] != keys) {
    gpu_copy(p->device, p->keys, 0, keys, 0, (size_t)count.most * 4);
    if (values) {
      gpu_copy(p->device, p->values, 0, values, 0, (size_t)count.most * 4);
    }
  }
}
#endif
