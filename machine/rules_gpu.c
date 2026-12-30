/* Runs the rules of gpu/shaders/machine_rules.glsl on the GPU, for all units of a
 * program at once. Each unit gets the bytes that machine_rules writes on the processor.
 */
#include "../gpu/device.h"
#include "plan.h"
#ifdef ZIRAN_GPU
#include "../gpu/primitives.h"
#include "../gpu/shaders/machine_items.h"
#include "../gpu/shaders/machine_layout.glsl"
#include "../gpu/shaders/machine_shrink.h"

/* The buffers in the order of gpu/shaders/machine.glsl. */
enum { ITEMS, SIZES, NEW_SIZES, NOTES, RELOCATIONS, CODE, WRONG, BUFFERS };

enum { GROUP = 64 /* items of one workgroup */ };

struct MachineGpu {
  GpuDevice *gpu;
  GpuProgram *write, *shrink;
  GpuPrimitives *primitives;
};

typedef struct {
  uint32_t first, count, mode;
} Push;

MachineGpu *machine_gpu(GpuDevice *gpu) {
  MachineGpu *g = calloc(1, sizeof *g);
  if (!g) {
    zx_error("out of memory");
  }
  g->gpu = gpu;
  g->write = gpu_program(gpu, &gpu_machine_items_shader, NULL, 0);
  g->shrink = gpu_program(gpu, &gpu_machine_shrink_shader, NULL, 0);
  g->primitives = gpu_primitives(gpu);
  return g;
}

void machine_gpu_free(MachineGpu *g) {
  if (g) {
    gpu_primitives_free(g->primitives);
    free(g);
  }
}

static void *memory(size_t count, size_t size) {
  void *made = malloc(count * size + 1);
  if (!made) {
    zx_error("out of memory");
  }
  return made;
}

/* Copies the items of a unit and counts items and relocations from those of the whole
 * program. */
static void copy_items(uint32_t *to, const MachineItems *from, uint32_t first_item,
                       uint32_t first_relocation) {
  memcpy(to, from->words, from->count * MI_WORDS * sizeof *to);
  for (size_t i = 0; i < from->count; i++, to += MI_WORDS) {
    int has_symbol = to[MI_BASE] == AT_SYMBOL;
    switch (to[MI_KIND] & 255) {
    case K_WORD:
      to[MI_X] += first_item;
      to[MI_TO] += first_item;
      break;
    case K_JUMP:
    case K_BRANCH:
    case K_CALL:
    case K_TABLE:
      to[MI_TO] += first_item;
      break;
    case K_CALL_SYMBOL:
    case K_THREAD:
      has_symbol = 1;
      break;
    default:
      break;
    }
    to[MI_INDEX] += has_symbol ? first_relocation : 0;
    to[MI_OFFSET] +=
        to[MI_KIND] >> MI_FLAG_SHIFT & FLAG_ABSOLUTE ? first_relocation : 0;
  }
}

static GpuBuffer *cleared(GpuDevice *gpu, size_t words) {
  GpuBuffer *made = gpu_buffer(gpu, words * 4);
  gpu_fill(gpu, made, 0, words * 4, 0);
  return made;
}

/* Runs PROGRAM once for each of COUNT items. */
static void dispatch(const MachineGpu *g, GpuProgram *program,
                     GpuBuffer *const *buffers, uint32_t count, uint32_t mode) {
  uint32_t groups = gpu_info(g->gpu)->group_count;
  groups = groups < 1u << 16 ? groups : 1u << 16;
  gpu_together(g->gpu, 1);
  for (uint32_t first = 0; first < count; first += groups * GROUP) {
    uint32_t rest = count - first;
    Push push = {first, rest < groups * GROUP ? rest : groups * GROUP, mode};
    gpu_dispatch(g->gpu, program, buffers, BUFFERS, &push, sizeof push,
                 (push.count + GROUP - 1) / GROUP);
  }
  gpu_together(g->gpu, 0);
}

/* What the whole program became. */
typedef struct {
  uint32_t *sizes, *places, *code;
} Whole;

static void check(const MachineGpu *g) {
  if (gpu_error(g->gpu)) {
    zx_error("--gpu failed: %s", gpu_error(g->gpu));
  }
}

/* Reads the sizes and makes places of them for good. The processor does it, because the
 * size of a K_PAD depends on everything before it. */
static void add_up(const MachineGpu *g, const uint32_t *items,
                   const MachineItems *units, uint32_t count, GpuBuffer *from,
                   uint32_t *sizes) {
  uint32_t at = 0;
  gpu_read(g->gpu, from, 0, sizes, count * (size_t)4);
  gpu_submit(g->gpu);
  check(g);
  for (uint32_t first = 0; first < count; units++) {
    at = machine_places(items + first * (size_t)MI_WORDS, sizes + first, sizes + first,
                        units->count, at, 1);
    first += (uint32_t)units->count;
  }
  sizes[count] = at;
}

static Whole run(const MachineGpu *g, const uint32_t *items, const MachineItems *units,
                 uint32_t count, uint32_t relocations) {
  GpuDevice *gpu = g->gpu;
  GpuBuffer *buffers[BUFFERS];
  Whole whole = {memory(count + (size_t)1, 4),
                 memory(relocations, 4 * RELOCATION_WORDS), NULL};
  uint32_t wrong = UINT32_MAX;
  size_t item_bytes = count * (size_t)MI_WORDS * 4;
  gpu_stage(gpu, "code: sizes");
  buffers[ITEMS] = gpu_buffer(gpu, item_bytes);
  gpu_write(gpu, buffers[ITEMS], 0, items, item_bytes);
  buffers[SIZES] = cleared(gpu, count + (size_t)1);
  buffers[NEW_SIZES] = cleared(gpu, count + (size_t)1);
  buffers[NOTES] = cleared(gpu, count);
  buffers[RELOCATIONS] = cleared(gpu, relocations * (size_t)RELOCATION_WORDS + 1);
  buffers[CODE] = cleared(gpu, 1);
  buffers[WRONG] = gpu_buffer(gpu, 4);
  gpu_fill(gpu, buffers[WRONG], 0, 4, UINT32_MAX);
  dispatch(g, g->write, buffers, count, MODE_SIZE);
  gpu_scan(g->primitives, buffers[NEW_SIZES], (GpuCount){count, NULL, 0});
  GpuBuffer *spare = buffers[SIZES];
  buffers[SIZES] = buffers[NEW_SIZES];
  buffers[NEW_SIZES] = spare;
  dispatch(g, g->shrink, buffers, count, MODE_SIZE);
  gpu_read(gpu, buffers[WRONG], 0, &wrong, 4);
  add_up(g, items, units, count, buffers[NEW_SIZES], whole.sizes);
  gpu_write(gpu, buffers[SIZES], 0, whole.sizes, (count + (size_t)1) * 4);
  if (wrong != UINT32_MAX) {
    zx_error("there are no rules for item %u", items[MI_WORDS * (size_t)wrong] & 255);
  }
  size_t words = whole.sizes[count] / 4 + (size_t)2;
  whole.code = memory(words, 4);
  gpu_stage(gpu, "code: write");
  gpu_release(gpu, buffers[CODE]);
  buffers[CODE] = cleared(gpu, words);
  dispatch(g, g->write, buffers, count, MODE_WRITE);
  gpu_read(gpu, buffers[CODE], 0, whole.code, words * 4);
  if (relocations) {
    gpu_read(gpu, buffers[RELOCATIONS], 0, whole.places,
             relocations * (size_t)RELOCATION_WORDS * 4);
  }
  gpu_submit(gpu);
  check(g);
  for (int i = 0; i < BUFFERS; i++) {
    gpu_release(gpu, buffers[i]);
  }
  return whole;
}

/* The part of a unit, which starts at 0 again. */
static void take_out(const Whole *whole, const MachineItems *items, uint32_t first_item,
                     uint32_t first_relocation, MachineCode *to) {
  const uint32_t *sizes = whole->sizes + first_item;
  uint32_t start = sizes[0], relocations = (uint32_t)items->relocation_count;
  to->size = sizes[items->count] - start;
  to->code = memory(to->size, 1);
  memcpy(to->code, (const char *)whole->code + start, to->size);
  to->sizes = memory(items->count + 1, 4);
  for (size_t i = 0; i <= items->count; i++) {
    to->sizes[i] = sizes[i] - start;
  }
  to->places = memory(relocations, 4 * RELOCATION_WORDS);
  for (uint32_t i = 0; i < relocations; i++) {
    uint32_t *place = to->places + i * RELOCATION_WORDS;
    memcpy(place, whole->places + (first_relocation + i) * (size_t)RELOCATION_WORDS,
           4 * RELOCATION_WORDS);
    place[0] -= start;
  }
}

void machine_rules_gpu(MachineGpu *g, const MachineItems *items, size_t count,
                       MachineCode *codes) {
  uint64_t item_count = 0;
  check(g);
  for (size_t i = 0; i < count; i++) {
    item_count += items[i].count;
  }
  if (item_count * MI_WORDS * 4 > gpu_info(g->gpu)->buffer_bytes ||
      item_count > UINT32_MAX / 64) {
    zx_error("--gpu cannot be used: the program is too large for this GPU");
  }
  uint32_t *words = memory(item_count, MI_WORDS * 4);
  uint32_t item = 0, relocation = 0;
  for (size_t i = 0; i < count; i++) {
    copy_items(words + item * (size_t)MI_WORDS, items + i, item, relocation);
    item += (uint32_t)items[i].count;
    relocation += (uint32_t)items[i].relocation_count;
  }
  Whole whole = {0};
  if (item) {
    whole = run(g, words, items, item, relocation);
  } else {
    whole.sizes = calloc(1, sizeof *whole.sizes);
  }
  free(words);
  item = relocation = 0;
  for (size_t i = 0; i < count; i++) {
    take_out(&whole, items + i, item, relocation, codes + i);
    item += (uint32_t)items[i].count;
    relocation += (uint32_t)items[i].relocation_count;
  }
  free(whole.sizes);
  free(whole.places);
  free(whole.code);
}
#else
/* gpu/build.c has said by now that there is no GPU. */
MachineGpu *machine_gpu(GpuDevice *gpu) {
  (void)gpu;
  return NULL;
}

void machine_gpu_free(MachineGpu *g) {
  (void)g;
}

void machine_rules_gpu(MachineGpu *g, const MachineItems *items, size_t count,
                       MachineCode *codes) {
  (void)g, (void)items, (void)count, (void)codes;
}
#endif
