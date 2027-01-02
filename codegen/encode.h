#ifndef ZIRAN_COMPILER_ENCODE_H
#define ZIRAN_COMPILER_ENCODE_H
#include "../core/compiler_image.h"

#ifdef ZIRAN_NATIVE
/* The native CLI builds one graph. Keep the prelink and finished bodies in
 * the same atomic file, and publish only after image verification. */
typedef struct {
  const ZxProgram *program;
  uint32_t base, count, init, linked;
  uint32_t *original;
  CompilerImage code;
  int reading;
} CPartCode;

extern CPartCode compiler_c_part;
void publish_c_part(void);
#endif

CompilerImage zx_encode_graph(const ZxProgram *, ZxRuntime *, ZxValue android);

#endif
