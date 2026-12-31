/* Runs the shaders that write machine code. See x86.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "x86.h"
#ifdef ZIRAN_GPU
#include "primitives.h"
#include "shaders/x86_homes.h"
#include "shaders/x86_items.h"
#include "shaders/x86_layout.glsl"
#include "shaders/x86_marks.h"
#include "shaders/x86_shrink.h"
#include "shaders/x86_uses.h"
#include "../../zx/heap.h"
#include <stdlib.h>
#include "x86_cache.h"

/* The buffers in the order of shaders/x86.glsl. */
enum {
  ITEMS,
  FUNCTIONS,
  LABELS,
  DEPTHS,
  WRITERS,
  NEEDS,
  REGISTER_NEEDS,
  USES,
  HOMES,
  FACTS,
  SIZES,
  NEW_SIZES,
  CODE,
  BUFFERS,
  GROUP = 64 /* items of one workgroup */
};

typedef struct {
  GpuDevice *gpu;
  GpuBuffer *buffers[BUFFERS];
  X86Push push;
} Work;

static GpuBuffer *filled(GpuDevice *gpu, size_t words, uint32_t value) {
  GpuBuffer *made = gpu_buffer(gpu, (words + 1) * 4);
  gpu_fill(gpu, made, 0, (words + 1) * 4, value);
  return made;
}

static GpuBuffer *copied(GpuDevice *gpu, const X86Words *from) {
  GpuBuffer *made = gpu_buffer(gpu, (from->count + 1) * 4);
  if (from->count) {
    gpu_write(gpu, made, 0, from->words, from->count * 4);
  }
  return made;
}

/* Runs PROGRAM once for each of COUNT items or functions. */
static void dispatch_range(Work *work, GpuProgram *program, uint32_t start,
                           uint32_t count) {
  const GpuInfo *info = gpu_info(work->gpu);
  uint32_t groups = info->group_count < 1u << 16 ? info->group_count : 1u << 16;
  gpu_together(work->gpu, 1);
  for (uint32_t first = 0; first < count; first += groups * GROUP) {
    uint32_t rest = count - first;
    work->push.first = start + first;
    work->push.count = rest < groups * GROUP ? rest : groups * GROUP;
    gpu_dispatch(work->gpu, program, work->buffers, BUFFERS, &work->push,
                 sizeof work->push, (work->push.count + GROUP - 1) / GROUP);
  }
  gpu_together(work->gpu, 0);
}

static void dispatch(Work *work, GpuProgram *program, uint32_t count) {
  dispatch_range(work, program, 0, count);
}

static void write_bodies(Work *work, GpuProgram *write, const X86Plan *plan,
                         const BodyCache *cache) {
  if (!cache->previous) {
    dispatch(work, write, cache->items);
    return;
  }
  uint32_t start = 0;
  for (uint32_t f = 0, i = 0; f < cache->count; f++) {
    uint32_t end = body_end(plan, i, cache->items, f);
    if (cache->keys[f].reused) {
      if (start < i) {
        dispatch_range(work, write, start, i - start);
      }
      start = end;
    }
    i = end;
  }
  if (start < cache->items) {
    dispatch_range(work, write, start, cache->items - start);
  }
}

int x86_generate(GpuDevice *gpu, const X86Plan *plan, X86Code *code) {
  uint32_t item_count = (uint32_t)(plan->items.count / ITEM_WORDS);
  uint32_t function_count = (uint32_t)(plan->functions.count / FUNCTION_WORDS);
  uint32_t register_count = plan->register_count;
  *code = (X86Code){0};
  if (!function_count) {
    return 1;
  }
  gpu_stage(gpu, "code: prepare");
  GpuProgram *marks = gpu_program(gpu, &gpu_x86_marks_shader, NULL, 0);
  GpuProgram *uses = gpu_program(gpu, &gpu_x86_uses_shader, NULL, 0);
  GpuProgram *homes = gpu_program(gpu, &gpu_x86_homes_shader, NULL, 0);
  GpuProgram *write = gpu_program(gpu, &gpu_x86_items_shader, NULL, 0);
  GpuProgram *shrink = gpu_program(gpu, &gpu_x86_shrink_shader, NULL, 0);
  GpuPrimitives *primitives = gpu_primitives(gpu);
  Work work = {.gpu = gpu,
               .push = {.item_count = item_count,
                        .code_base = x86_code_base(plan),
                        .data_base = x86_data_base()}};
  work.buffers[ITEMS] = copied(gpu, &plan->items);
  work.buffers[FUNCTIONS] = copied(gpu, &plan->functions);
  work.buffers[LABELS] = filled(gpu, item_count, 0);
  work.buffers[DEPTHS] = filled(gpu, item_count + (size_t)1, 0);
  work.buffers[WRITERS] = filled(gpu, 2 * (size_t)register_count, 0);
  work.buffers[NEEDS] = filled(gpu, item_count, 0);
  work.buffers[REGISTER_NEEDS] = filled(gpu, register_count, 0);
  work.buffers[USES] = filled(gpu, 2 * (size_t)register_count, 0);
  work.buffers[HOMES] = filled(gpu, 2 * (size_t)register_count, NO_REGISTER);
  work.buffers[FACTS] = filled(gpu, function_count * (size_t)FACT_WORDS, 0);
  work.buffers[SIZES] = filled(gpu, 2 * (size_t)item_count, 0);
  work.buffers[NEW_SIZES] = filled(gpu, 2 * (size_t)item_count, 0);
  work.buffers[CODE] = filled(gpu, 1, 0);

  gpu_stage(gpu, "code: registers");
  dispatch(&work, marks, item_count);
  gpu_scan(primitives, work.buffers[DEPTHS], (GpuCount){item_count + 1, NULL, 0});
  dispatch(&work, uses, item_count);
  dispatch(&work, homes, function_count);
  gpu_stage(gpu, "code: sizes");
  work.push.mode = MODE_SIZE;
  for (int turn = 0; turn < 2; turn++) {
    dispatch(&work, turn ? shrink : write, item_count);
    gpu_scan(primitives, work.buffers[NEW_SIZES], (GpuCount){2 * item_count, NULL, 0});
    GpuBuffer *spare = work.buffers[SIZES];
    work.buffers[SIZES] = work.buffers[NEW_SIZES];
    work.buffers[NEW_SIZES] = spare;
  }
  uint32_t bytes = 0, main_bytes = 0;
  BodyCache cache = {.count = function_count, .items = item_count};
  size_t size_bytes = (2 * (size_t)item_count + 1) * 4;
  if (plan->body_cache && size_bytes <= BODY_LIMIT) {
    cache.sizes = malloc(size_bytes);
    if (!cache.sizes) {
      zx_error("out of memory");
    }
    gpu_read(gpu, work.buffers[SIZES], 0, cache.sizes, size_bytes);
  } else {
    gpu_read(gpu, work.buffers[SIZES], (size_t)item_count * 4, &main_bytes, 4);
    gpu_read(gpu, work.buffers[SIZES], size_bytes - 4, &bytes, 4);
  }
  int done = gpu_submit(gpu);
  uint32_t *facts = NULL;
  if (done) {
    if (cache.sizes) {
      main_bytes = cache.sizes[item_count];
      bytes = cache.sizes[2 * (size_t)item_count];
      body_load(&cache, plan, bytes);
    }
    size_t words = bytes / 4 + (size_t)1;
    code->words = malloc(words * 4);
    code->entries = malloc((function_count + (size_t)1) * sizeof *code->entries);
    facts = malloc(function_count * (size_t)FACT_WORDS * 4);
    if (!code->words || !code->entries || !facts) {
      zx_error("out of memory");
    }
    code->entries[function_count] = work.push.code_base + main_bytes;
    code->bytes = bytes;
    gpu_stage(gpu, "code: write");
    gpu_release(gpu, work.buffers[CODE]);
    work.buffers[CODE] = filled(gpu, words, 0);
    work.push.mode = MODE_WRITE;
    write_bodies(&work, write, plan, &cache);
    gpu_read(gpu, work.buffers[CODE], 0, code->words, words * 4);
    gpu_read(gpu, work.buffers[FACTS], 0, facts,
             function_count * (size_t)FACT_WORDS * 4);
    done = gpu_submit(gpu);
  }
  for (uint32_t f = 0; done && f < function_count; f++) {
    uint32_t error = facts[f * FACT_WORDS + FACT_ERROR];
    if (error) {
      const uint32_t *item = plan->items.words + (error - 1) * (size_t)ITEM_WORDS;
      gpu_fail(gpu, "the shaders have no machine code for kind %u in function %u",
               item[ITEM_KIND] & 255,
               plan->functions.words[f * FUNCTION_WORDS + FUNCTION_ID]);
      done = 0;
    }
    code->entries[f] = facts[f * FACT_WORDS + FACT_ENTRY];
  }
  if (done && cache.previous) {
    for (uint32_t f = 0, i = 0; f < function_count; f++) {
      uint32_t end = body_end(plan, i, item_count, f);
      if (cache.keys[f].reused) {
        code->entries[f] = work.push.code_base + cache.sizes[i];
        for (uint32_t side = 0; side < 2; side++) {
          uint32_t *layout = cache.sizes + side * item_count;
          memcpy((unsigned char *)code->words + layout[i], cache.previous + layout[i],
                 layout[end] - layout[i]);
        }
      }
      i = end;
    }
  }
  if (done) {
    body_save(&cache, plan->body_cache, code);
  }
  free(cache.previous);
  free(cache.sizes);
  free(cache.keys);
  free(facts);
  for (uint32_t i = 0; i < BUFFERS; i++) {
    gpu_release(gpu, work.buffers[i]);
  }
  gpu_primitives_free(primitives);
  if (!done) {
    x86_code_free(code);
  }
  return done;
}
#else
typedef int x86_gpu_unused;
#endif
