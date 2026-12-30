#ifndef ZIRAN_COMPILER_ENCODE_H
#define ZIRAN_COMPILER_ENCODE_H
#include "../../zx/runtime.h"
#include <stdlib.h>

typedef struct {
  unsigned char *data;
  size_t length, capacity;
} CompilerImage;

CompilerImage zx_encode_graph(const ZxProgram *, ZxRuntime *, ZxValue android);

/* The runtime does not free a function's debug tables, because functions that move to
 * another program take the same tables along. These two free them as well. */
static inline void compiler_dispose_function(ZxFunction *f) {
  free(f->debug_info);
  free(f->debug_scope);
  f->debug_info = f->debug_scope = NULL;
  zx_dispose_function(f);
}

static inline void compiler_dispose(ZxRuntime *r) {
  for (uint32_t i = 0; i < r->program.function_count; i++) {
    ZxFunction *f = &r->program.functions[i];
    free(f->debug_info);
    free(f->debug_scope);
    f->debug_info = f->debug_scope = NULL;
  }
  zx_dispose(r);
}

#endif
