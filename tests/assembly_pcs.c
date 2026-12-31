#include "zx/heap.h"
#include "zx/memory.h"
#include <stdio.h>
#include "pcs.h"

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
static ZxRuntime runtime;

/* ZX widens narrow scalars to i32 and passes aggregate offsets. The reference
 * translation unit receives the original C types through the platform ABI. */
#define INPUTS int, float, unsigned, double, int, unsigned, unsigned, unsigned, float
typedef unsigned StructEntry(unsigned, ZxMemory *, void *, unsigned, INPUTS);
typedef unsigned ScalarEntry(unsigned, ZxMemory *, void *, INPUTS);
extern StructEntry SMALL, LARGE;
extern ScalarEntry BYTERESULT, SHORTRESULT;

static int check(unsigned t, unsigned base) {
  ZxMemory *m = &runtime.memory;
  unsigned stack = m->stack, big = base + 8, dest = base + 32;
  I8 a = t;
  U8 b = 255 - t;
  I16 c = t * 257;
  U16 u = 65535 - t * 257;
  float x = (int)t * 0.125f - 5.25f, z = -x * 0.25f;
  double y = t * 0.0625 + 0x1p-29;
  Small s = {t + 127, t + 1, t * 513};
  Large l = {{t * 3, t * 5, t * 127}, u ^ 0x8001, c ^ 0x7fff, -y * 3};
  memset(m->base + base, 0xa5, 64);
  memcpy(m->base + base, &s, sizeof s);
  memcpy(m->base + big, &l, sizeof l);
#define VALUES a, x, b, y, c, base, u, big, z
  Small tiny = small(ARGS);
  if (SMALL(32, m, NULL, dest, VALUES) != dest ||
      memcmp(m->base + dest, &tiny, sizeof tiny) ||
      m->base[dest + sizeof tiny] != 0xa5) {
    return 1;
  }
  Large want = large(ARGS);
  if (LARGE(32, m, NULL, dest, VALUES) != dest ||
      memcmp(m->base + dest, &want, sizeof want)) {
    return 2;
  }
  if (BYTERESULT(32, m, NULL, VALUES) != (unsigned)byteResult(ARGS)) {
    return 3;
  }
  if (SHORTRESULT(32, m, NULL, VALUES) != shortResult(ARGS)) {
    return 4;
  }
  if (m->stack != stack || m->base[dest - 1] != 0xa5 ||
      m->base[dest + sizeof want] != 0xa5 || memcmp(m->base + base, &s, sizeof s) ||
      memcmp(m->base + big, &l, sizeof l)) {
    return 5;
  }
  return 0;
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  zx_memory_stack_start(&runtime.memory);
  unsigned base = zx_memory_alloc(&runtime.memory, 64);
  if (!base) {
    return 6;
  }
  for (unsigned t = 0; t < 256; t++) {
    int error = check(t, base);
    if (error) {
      fprintf(stderr, "case %u failed check %d\n", t, error);
      return error;
    }
  }
  zx_dispose(&runtime);
  return 0;
}
