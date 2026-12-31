/* Runs the rules of gpu/shaders/machine_rules.glsl on the processor, for one unit.
 * Every thread has its own state, so units can go to different threads. */
#include "plan.h"
#include <stdbool.h>

#define RULE static
#define STATE static _Thread_local
typedef uint32_t uint;

STATE const uint *items;
STATE uint *sizes, *new_sizes, *notes, *relocations, *code;
STATE uint mode;
#define atomicOr(word, bits) ((word) |= (bits))
#include "../gpu/shaders/machine_layout.glsl"
#include "../gpu/shaders/machine_rules.glsl"

enum { MOST_LOOP_ITEMS = 64, CASE_BYTES = 16 };

static void *numbers(size_t count) {
  void *made = calloc(count + 1, sizeof(uint));
  if (!made) {
    zx_error("out of memory");
  }
  return made;
}

static uint32_t kind_of(const uint32_t *words, size_t i) {
  return words[MI_WORDS * i] & 255;
}

/* What a jump of SIZE bytes needs in front of it at AT. */
static uint32_t pad_of(uint32_t at, uint32_t size) {
  uint32_t left = LINE - at % LINE;
  return size >= left && size <= MOST_PAD ? left : 0;
}

static unsigned pad_detail(const uint32_t *words, size_t i) {
  return words[MI_WORDS * i] >> MI_DETAIL_SHIFT & 63;
}

/* The processor finds its decoded instructions by blocks of 32 bytes. A case that
 * begins at the end of one needs two of them right behind the jump, which it cannot
 * foresee as well as others. */
static uint32_t pad_of_case(uint32_t at) {
  return (CASE_BYTES - at % CASE_BYTES) % CASE_BYTES;
}

/* Where such cases lie in a 64-byte line changes how well the processor foresees them.
 * A fixed start keeps that the same whatever other code is in the file. */
static uint32_t pad_of_start(uint32_t at) {
  return (START_BYTES - at % START_BYTES) % START_BYTES;
}

/* How many pads the items from I to END need if the first one is at AT. */
static uint32_t pads_in(const uint32_t *words, const uint32_t *sizes, size_t i,
                        size_t end, uint32_t at) {
  uint32_t pads = 0;
  for (; i <= end; i++) {
    uint32_t size = sizes[i];
    if (kind_of(words, i) == K_PAD) {
      unsigned detail = pad_detail(words, i);
      size = detail == PAD_JUMP   ? pad_of(at, sizes[i + 1])
             : detail == PAD_CASE ? pad_of_case(at)
                                  : 0;
      pads += detail == PAD_JUMP && size;
    }
    at += size;
  }
  return pads;
}

/* The pad at I is in front of a small loop, whose last jump is the item END. As many
 * bytes there as leave the fewest pads in the loop, where they would run every time. */
static uint32_t pad_of_loop(const uint32_t *words, const uint32_t *sizes, size_t i,
                            size_t end, uint32_t at) {
  if (end <= i || end - i > MOST_LOOP_ITEMS) {
    return 0;
  }
  uint32_t best = 0, fewest = pads_in(words, sizes, i + 1, end, at);
  for (uint32_t size = 1; fewest && size <= MOST_PAD; size++) {
    uint32_t pads = pads_in(words, sizes, i + 1, end, at + size);
    if (pads < fewest) {
      fewest = pads;
      best = size;
    }
  }
  return best;
}

uint32_t machine_places(const uint32_t *words, const uint32_t *from, uint32_t *to,
                        size_t count, uint32_t start, int last) {
  uint32_t at = start;
  for (size_t i = 0; i < count; i++) {
    uint32_t size = from[i];
    if (last && kind_of(words, i) == K_PAD) {
      uint32_t next = i + 1 < count ? from[i + 1] : 0;
      if (pad_detail(words, i) == PAD_CASE) {
        size = pad_of_case(at - start);
      } else if (pad_detail(words, i) == PAD_START) {
        size = pad_of_start(at - start);
      } else if (pad_detail(words, i) == PAD_LOOP) {
        size = pad_of_loop(words, from, i, words[MI_WORDS * i + MI_TO], at - start);
      } else if (i + 1 < count && kind_of(words, i + 1) == K_WORD) {
        /* Table entries are four-byte offsets or eight-byte addresses. */
        size = (LINE - (at - start) % LINE) & (next - 1);
      } else {
        size = pad_of(at - start, next);
      }
    }
    to[i] = at;
    if (size > UINT32_MAX / 4 - at) {
      zx_error("the code of a file is too large");
    }
    at += size;
  }
  return at;
}

void machine_rules(const MachineItems *from, MachineCode *to) {
  uint count = (uint)from->count;
  items = from->words;
  sizes = numbers(count);
  new_sizes = numbers(count);
  notes = numbers(count);
  relocations = numbers(RELOCATION_WORDS * from->relocation_count);
  mode = MODE_SIZE;
  for (uint i = 0; i < count; i++) {
    machine_item(i);
    if (notes[i] & NOTE_ERROR) {
      zx_error("there are no rules for item %u", from->words[MI_WORDS * i] & 255);
    }
  }
  sizes[count] = machine_places(items, new_sizes, sizes, count, 0, 0);
  for (uint i = 0; i < count; i++) {
    machine_shrink(i);
  }
  sizes[count] = machine_places(items, new_sizes, sizes, count, 0, 1);
  code = numbers(sizes[count] / 4 + 2);
  mode = MODE_WRITE;
  for (uint i = 0; i < count; i++) {
    machine_item(i);
  }
  free(new_sizes);
  free(notes);
  *to = (MachineCode){.code = (unsigned char *)code,
                      .size = sizes[count],
                      .sizes = sizes,
                      .places = relocations};
}
