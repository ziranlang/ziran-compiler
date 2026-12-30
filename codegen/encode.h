#ifndef ZIRAN_COMPILER_ENCODE_H
#define ZIRAN_COMPILER_ENCODE_H
#include "../../zx/runtime.h"
#include <stdlib.h>

typedef struct {
  unsigned char *data;
  size_t length, capacity;
} CompilerImage;

CompilerImage zx_encode_graph(const ZxProgram *, ZxRuntime *, ZxValue android);

/* The function owns its code and debug tables even when moved to a new graph. */
static inline void compiler_dispose_function(ZxFunction *f) {
  zx_dispose_function(f);
}

static inline void compiler_dispose(ZxRuntime *r) { zx_dispose(r); }

#endif
