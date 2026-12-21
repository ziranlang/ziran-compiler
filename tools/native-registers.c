/* Exercise the native emitter on register aliases and branches that depend
 * on allocation choices. Link with function sections and --gc-sections. */
#include "../codegen/native/llvm.c"
#include <assert.h>

void zx_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  abort();
}

#define OP(name, ...)                                                                  \
  (ZxInstruction) {                                                                    \
    ZX_OP_##name, sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t), (uint32_t[]) { \
      __VA_ARGS__                                                                      \
    }                                                                                  \
  }

static void check_emission(ZxFunction *f, int live) {
  char *ir = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&ir, &size);
  assert(stream);
  body(stream, f, 0, 0, 1, NULL);
  assert(!fclose(stream));
  assert((strstr(ir, "call void @zx_op_BUILTIN(") != NULL) == live);
  assert(!strstr(ir, "call void @zx_op_TYPED_CONVERT("));
  assert(strstr(ir, "uitofp i32 %res0 to double"));
  free(ir);
}

int main(void) {
  ZxInstruction code[] = {OP(BUILTIN, 1, ZX_BUILTIN_VALUE_TYPE),
                          OP(CALL, 2, 1, 2),
                          OP(TYPED_CONVERT, 2, 5, ZX01_F64, ZX01_I32, 2),
                          OP(BRANCH, 2, 6),
                          OP(CLEAR, 1, 1),
                          OP(JUMP, 7),
                          OP(MOVE, 1, 2),
                          OP(RETURN, 1)};
  ZxFunction f = {.code = code, .length = 8, .registers = 3};
  check_emission(&f, 0);
  code[6] = OP(MOVE, 1, 1);
  check_emission(&f, 1);
  code[6] = OP(RETURN, 2);
  code[4] = OP(CALL, 1, 2, 1);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(TYPED_STORE, 0, 1, 2);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(TYPED_CONVERT, 1, 5, ZX01_F64, ZX01_I32, 1);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(JUMP, 3);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(RETURN, 2);
  assert(register_dead_after(&f, 2, 1));
  code[3] = OP(BRANCH, 1, 6);
  assert(!register_dead_after(&f, 2, 1));
  code[3] = OP(BRANCH, 2, 4);
  unsigned budget = 2;
  assert(!dead_on_paths(&f, 3, 1, &budget));
  puts("PASS native register liveness and tag conversion");
  return 0;
}
