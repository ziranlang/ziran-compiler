#ifndef ZIRAN_C99_RUNTIME_API_H
#define ZIRAN_C99_RUNTIME_API_H
/* Runtime consumers use the engine's value tags. Guest declaration annotations
 * with the same spellings must stay disabled even after later libc includes. */
#include <ziran_value.h>
#undef ZX_VOID
#undef ZX_NUMBER
#undef ZX_BOOLEAN
#undef ZX_STRING
#undef ZX_ARRAY
#undef ZX_NULL
#undef ZX_PROMISE
#include "../../../../../zx/runtime.h"
#endif
