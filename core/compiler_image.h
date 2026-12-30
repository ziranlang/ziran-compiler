#ifndef ZIRAN_COMPILER_IMAGE_H
#define ZIRAN_COMPILER_IMAGE_H
#include "../../zx/runtime.h"
#include <stdlib.h>

typedef struct {
  unsigned char *data;
  size_t length, capacity;
} CompilerImage;

/* The function owns its code and debug tables even when moved to a new graph. */
static inline void compiler_dispose_function(ZxFunction *f) {
  zx_dispose_function(f);
}

static inline void compiler_dispose(ZxRuntime *r) {
  zx_dispose(r);
}

#endif
