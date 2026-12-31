/* Runs the rules of the machine code shaders on the processor and compares the bytes
 * with the GPU's, for test_gpu_x86.py alone. A build never uses this.
 *
 *   x86_rules IMAGE...          compare
 *   x86_rules --time IMAGE...   say how long each takes, too */
#include "../x86.h"
#include "../../../zx/heap.h"
#include "../../../zx/image.h"
#include "../shaders/x86_layout.glsl"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

static const uint *items, *functions;
static uint *labels, *depths, *writers, *needs, *register_needs, *uses, *homes, *facts;
static uint *sizes, *new_sizes, *code;
static uint mode, item_count, code_base, data_base;

#define atomicOr(place, value) ((place) |= (value))
#define atomicAdd(place, value) ((place) += (value))
#define atomicMax(place, value) ((place) = (place) > (value) ? (place) : (value))
#define COUNT_BITS(x) ((uint)__builtin_popcount(x))
#include "../shaders/x86_rules.glsl"

static uint *zeros(size_t count) {
  uint *words = calloc(count + 1, sizeof *words);
  if (!words) {
    zx_error("out of memory");
  }
  return words;
}

static void scan(uint *words, size_t count) {
  uint sum = 0;
  for (size_t i = 0; i <= count; i++) {
    uint value = words[i];
    words[i] = sum;
    sum += value;
  }
}

static void rules_generate(const X86Plan *plan, X86Code *result) {
  size_t function_count = plan->functions.count / FUNCTION_WORDS;
  items = plan->items.words;
  functions = plan->functions.words;
  item_count = (uint)(plan->items.count / ITEM_WORDS);
  code_base = x86_code_base(plan);
  data_base = x86_data_base();
  labels = zeros(item_count);
  depths = zeros(item_count + (size_t)2);
  writers = zeros(2 * (size_t)plan->register_count);
  needs = zeros(item_count);
  register_needs = zeros(plan->register_count);
  uses = zeros(2 * (size_t)plan->register_count);
  homes = zeros(2 * (size_t)plan->register_count);
  memset(homes, 0xff, 2 * (size_t)plan->register_count * sizeof *homes);
  facts = zeros(function_count * FACT_WORDS);
  sizes = zeros(2 * (size_t)item_count + 1);
  new_sizes = zeros(2 * (size_t)item_count + 1);
  for (uint i = 0; i < item_count; i++) {
    x86_mark(i);
  }
  scan(depths, item_count + (size_t)1);
  for (uint i = 0; i < item_count; i++) {
    x86_use(i);
  }
  for (uint f = 0; f < function_count; f++) {
    x86_home(f);
  }
  mode = MODE_SIZE;
  for (int shrink = 0; shrink < 2; shrink++) {
    for (uint i = 0; i < item_count; i++) {
      if (shrink) {
        x86_shrink(i);
      } else {
        x86_item(i);
      }
    }
    scan(new_sizes, 2 * (size_t)item_count);
    uint *spare = sizes;
    sizes = new_sizes;
    new_sizes = spare;
    new_sizes[2 * (size_t)item_count] = 0;
  }
  result->bytes = sizes[2 * (size_t)item_count];
  code = zeros(result->bytes / 4 + 1);
  mode = MODE_WRITE;
  for (uint i = 0; i < item_count; i++) {
    x86_item(i);
  }
  result->words = code;
  result->entries = zeros(function_count);
  result->entries[function_count] = code_base + sizes[item_count];
  for (size_t f = 0; f < function_count; f++) {
    if (facts[f * FACT_WORDS + FACT_ERROR]) {
      uint i = facts[f * FACT_WORDS + FACT_ERROR] - 1;
      zx_error("item %u of kind %u has no code", i, KIND_OF(i));
    }
    result->entries[f] = facts[f * FACT_WORDS + FACT_ENTRY];
  }
  uint *all[] = {labels, depths, writers, needs, register_needs,
                 uses,   homes,  facts,   sizes, new_sizes};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    free(all[i]);
  }
}

static double milliseconds(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec * 1e3 + (double)now.tv_nsec / 1e6;
}

static int compare(GpuDevice *gpu, const char *path, int timed) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    zx_error("cannot read %s", path);
  }
  CompilerImage image = {0};
  fseek(file, 0, SEEK_END);
  image.length = (size_t)ftell(file);
  rewind(file);
  image.data = malloc(image.length + 1);
  if (!image.data || fread(image.data, 1, image.length, file) != image.length) {
    zx_error("cannot read %s", path);
  }
  fclose(file);
  ZxRuntime runtime = {0};
  zx_load(&runtime, image.data, image.length);
  double start = milliseconds();
  X86Plan *plan = x86_plan(&runtime.program, NULL);
  double planned = milliseconds();
  X86Code here = {0}, there = {0};
  rules_generate(plan, &here);
  double processor = milliseconds();
  if (!x86_generate(gpu, plan, &there)) {
    zx_error("%s", gpu_error(gpu));
  }
  double first = milliseconds();
  if (timed) {
    /* Once more, without the time to prepare the shaders. */
    x86_code_free(&there);
    x86_generate(gpu, plan, &there);
    printf("%s: %zu items, %zu bytes; prepare %.2f ms, processor %.2f ms, GPU %.2f ms "
           "(first %.2f ms)\n",
           path, plan->items.count / ITEM_WORDS, here.bytes, planned - start,
           processor - planned, milliseconds() - first, first - processor);
  }
  size_t functions_done = plan->functions.count / FUNCTION_WORDS;
  int same =
      !functions_done ||
      (here.bytes == there.bytes && !memcmp(here.words, there.words, here.bytes) &&
       !memcmp(here.entries, there.entries, (functions_done + 1) * sizeof(uint32_t)));
  if (!same) {
    printf("%s: the GPU wrote other bytes than the processor\n", path);
  }
  x86_code_free(&here);
  x86_code_free(&there);
  x86_plan_free(plan);
  return same;
}

int main(int count, char **paths) {
  char reason[GPU_REASON];
  GpuDevice *gpu = gpu_open(NULL, reason);
  if (!gpu) {
    puts(reason);
    return 2;
  }
  int timed = count > 1 && !strcmp(paths[1], "--time"), same = 1;
  for (int i = 1 + timed; i < count; i++) {
    same &= compare(gpu, paths[i], timed);
  }
  gpu_close(gpu);
  return !same;
}
