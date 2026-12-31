#include "zx/heap.h"
#include "zx/memory.h"
#include <stdio.h>
#include "groups.inc"

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
static ZxRuntime runtime;
static unsigned start, callbacks;

typedef unsigned Entry(unsigned, ZxMemory *, void *, unsigned, unsigned, unsigned,
                       unsigned, unsigned, unsigned, double);

/* The typed ZX interface uses offsets. Keep the C side by value in both
 * directions, including the result, and force actual indirect ABI calls. */
#define TYPE F4
#include "assembly_hfa_case.h"
#undef TYPE
#define TYPE D4
#include "assembly_hfa_case.h"
#undef TYPE
#define FIFTH
#define TYPE F5
#include "assembly_hfa_case.h"
#undef TYPE
#undef FIFTH

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  zx_memory_stack_start(&runtime.memory);
  start = zx_memory_alloc(&runtime.memory, 416);
  if (!start || !checkF4() || !checkD4() || !checkF5() || callbacks != 192) {
    return 1;
  }
  zx_dispose(&runtime);
  return 0;
}
