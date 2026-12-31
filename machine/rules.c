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

static void *numbers(size_t count) {
  void *made = calloc(count + 1, sizeof(uint));
  if (!made) {
    zx_error("out of memory");
  }
  return made;
}

uint32_t machine_places(const uint32_t *words, const uint32_t *from, uint32_t *to,
                        size_t count, uint32_t start, int last) {
  uint32_t at = start;
  for (size_t i = 0; i < count; i++) {
    uint32_t size = from[i];
    if (last && (words[MI_WORDS * i] & 255) == K_PAD) {
      uint32_t left = LINE - (at - start) % LINE,
               next = i + 1 < count ? from[i + 1] : 0;
      if (i + 1 < count && (words[MI_WORDS * (i + 1)] & 255) == K_WORD) {
        /* Table entries are four-byte offsets or eight-byte addresses. */
        size = left & (next - 1);
      } else {
        size = next >= left && next <= MOST_PAD ? left : 0;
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
