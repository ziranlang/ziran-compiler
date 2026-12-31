#include "zx/heap.h"
#include "zx/memory.h"
#include <stdio.h>

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
static ZxRuntime runtime;

static const struct {
  unsigned size;
  const char *hex;
} cases[] = {

#include "cases.inc"
};

static const struct {
  double a, b;
  const char *color;
} swatches[] = {

#include "swatches.inc"
};

static int check(ZxValue *args) {
  const unsigned ids[] = {SWATCH, PAINT, ENCODE, DECODE, VALID, PACKAGE_IDS};
  for (unsigned i = 0; i < sizeof ids / sizeof *ids; i++) {
    const ZxFunction *fn = &runtime.program.functions[ids[i]];
    if (!fn->native || fn->native == zx_interpret) {
      fprintf(stderr, "Missing native body %u\n", ids[i]);
      return 1;
    }
  }
  zx_memory_stack_start(&runtime.memory);
  uint32_t stack = runtime.memory.stack;
  for (unsigned i = 0; i < sizeof swatches / sizeof *swatches; ++i) {
    args[0] = zx_number(swatches[i].a);
    args[1] = zx_number(swatches[i].b);
    args[0] = zx_call_direct(&runtime, SWATCH, args, 2);
    if (args[0].type != ZX_STRING ||
        zx_string_order(args[0], zx_utf8(&runtime, swatches[i].color)) ||
        runtime.frame || runtime.depth || runtime.memory.stack != stack) {
      fprintf(stderr, "swatch %u expected %s\n", i, swatches[i].color);
      return 9;
    }
  }
  ZxValue color[] = {zx_number(-1), zx_number(171.875), zx_number(256)};
  args[0] = zx_call_direct(&runtime, PAINT, color, 3);
  if (args[0].type != ZX_STRING ||
      zx_string_order(args[0], zx_utf8(&runtime, "#00abff"))) {
    return 2;
  }
  for (unsigned k = 0; k < sizeof cases / sizeof *cases; k++) {
    unsigned n = cases[k].size;
    args[0] = zx_heap_value(&runtime, ZX_ARRAY, n);
    for (unsigned i = 0; i < n; i++) {
      args[0].heap->items[i] = zx_number((73 * i + n) & 255);
    }
    args[0] = zx_call_direct(&runtime, ENCODE, args, 1);
    zx_collect(&runtime);
    if (args[0].type != ZX_STRING ||
        zx_string_order(args[0], zx_utf8(&runtime, cases[k].hex))) {
      return 3;
    }
    for (unsigned delta = 0; delta < 2; delta++) {
      args[1] = zx_number(2 * n + delta);
      ZxValue valid = zx_call_direct(&runtime, VALID, args, 2);
      if (valid.type != ZX_BOOLEAN || valid.number != !delta) {
        return 4;
      }
    }
    ZxValue bytes = zx_call_direct(&runtime, DECODE, args, 1);
    if (bytes.type != ZX_ARRAY || bytes.heap->length != n) {
      return 5;
    }
    for (unsigned i = 0; i < n; i++) {
      ZxValue item = bytes.heap->items[i];
      if (item.type != ZX_NUMBER || item.number != ((73 * i + n) & 255)) {
        return 6;
      }
    }
    if (runtime.frame || runtime.depth || runtime.memory.stack != stack) {
      return 7;
    }
  }
  const char *invalid[] = {"abc", "0g", "-1"};
  for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; i++) {
    args[0] = zx_utf8(&runtime, invalid[i]);
    if (zx_call_direct(&runtime, DECODE, args, 1).type != ZX_VOID) {
      return 8;
    }
  }
  return 0;
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  ZxValue args[] = {zx_void(), zx_void()};
  ZxRoots roots = {runtime.roots, args, 2};
  runtime.roots = &roots;
  int status = check(args);
  runtime.roots = roots.parent;
  zx_dispose(&runtime);
  return status;
}
