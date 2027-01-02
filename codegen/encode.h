#ifndef ZIRAN_COMPILER_ENCODE_H
#define ZIRAN_COMPILER_ENCODE_H
#include "typed_ir.h"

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

/* Parallel to program.functions. Nonempty bodies replace register lowering.
 * Encoding consumes the bodies and may compact live entries to the front.
 * The caller retains all allocations, including pruned entries. */
typedef struct {
  IrWords body, lines;
  uint32_t values;
} IrFunction;

CompilerImage zx_encode_ir(const ZxProgram *, ZxRuntime *, ZxValue android,
                           IrFunction *);
/* Transfers the heap buffers in every entry, including pruned bodies. The
 * caller owns the array itself and receives cleared entries on success. */
CompilerImage zx_encode_owned_ir(const ZxProgram *, ZxRuntime *, ZxValue android,
                                 IrFunction *);
CompilerImage zx_encode_graph(const ZxProgram *, ZxRuntime *, ZxValue android);

#endif
