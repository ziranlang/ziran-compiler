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

/* Makes places of the sizes. */
static void add_up(uint count) {
  uint at = 0;
  for (uint i = 0; i < count; i++) {
    uint size = new_sizes[i];
    sizes[i] = at;
    if (size > UINT32_MAX / 4 - at) {
      zx_error("the code of a file is too large");
    }
    at += size;
  }
  sizes[count] = at;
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
  add_up(count);
  for (uint i = 0; i < count; i++) {
    machine_shrink(i);
  }
  add_up(count);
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
