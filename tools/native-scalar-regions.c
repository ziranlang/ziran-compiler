/* Real scalar leaf and guarded managed paths, including local aliases. */
#include "../codegen/native/llvm.c"
#include <assert.h>

FILE *host_tmpfile(void) {
  return tmpfile();
}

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

static void check_symbols(const ZxProgram *p) {
  char module[1][65];
  memset(module[0], 'b', 64);
  module[0][64] = 0;
  uint32_t ordinals[2][3] = {{7, 8, 9}, {8, 9, 7}};
  const char *suffixes[] = {"leaf_native",     "leaf_region_128", "leaf_region_table",
                            "leaf_region_map", "typed_128",       "typed_table",
                            "typed_map",       "table",           "map"};
  for (unsigned k = 0; k < sizeof suffixes / sizeof *suffixes; k++) {
    char *symbols[2] = {0};
    for (unsigned relocation = 0; relocation < 2; relocation++) {
      size_t size = 0;
      FILE *stream = open_memstream(symbols + relocation, &size);
      unsigned char functions[3] = {0}, modules[1] = {0};
      NativeUnitNames names = {
          .program = p, .modules = module, .ordinals = ordinals[relocation]};
      char symbol[96];
      snprintf(symbol, sizeof symbol, "zx_region_%u_%s", relocation ? 2 : 0,
               suffixes[k]);
      assert(stream);
      native_unit_symbol(stream, &names, symbol, functions, modules);
      assert(!fclose(stream));
      assert(strstr(symbols[relocation], "@zx_region_u_bbbbbbbb"));
      assert(!functions[0] && !functions[1] && !functions[2]);
    }
    assert(!strcmp(symbols[0], symbols[1]));
    free(symbols[0]);
    free(symbols[1]);
  }
}

int main(int argc, char **argv) {
  unsigned count = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 2305;
  assert(count >= 1025 && count <= 100005);
  unsigned char parameters[] = {ZX_NUMBER};
  ZxFunction functions[3] = {0};
  for (unsigned id = 0; id < 3; id++) {
    ZxFunction *f = functions + id;
    *f = (ZxFunction){.arity = 1,
                      .locals = 3,
                      .registers = 6,
                      .parameters = parameters,
                      .length = id == 2 ? 6 : count};
    f->code = calloc(f->length, sizeof *f->code);
    assert(f->code);
    uint32_t *fill = malloc(4 * sizeof *fill);
    assert(fill);
    fill[0] = 0;
    fill[1] = id == 1 ? 1 : 0;
    fill[2] = 0;
    fill[3] = 2;
    for (unsigned pc = 0; pc < f->length; pc++) {
      f->code[pc] =
          (ZxInstruction){id == 1 ? ZX_OP_UNARY : ZX_OP_BINARY, id == 1 ? 3 : 4, fill};
    }
    f->code[0] = OP(LINE, 77);
    f->code[1] = OP(ARGUMENT, 0, 0);
    if (id == 1) {
      /* Numeric identity into another register after one negation, copied
         back: a lowering that drops it returns the wrong sign. */
      f->code[5] = OP(UNARY, 1, 2, 0);
      f->code[6] = OP(MOVE, 0, 1);
    }
    f->code[2] = OP(LOCAL_GET, 1, 0);
    f->code[3] = OP(NUMBER, 2, 0, 0x3ff00000); /* 1 */
    f->code[f->length - 6] = OP(LOCAL_NEW, 2, 1);
    f->code[f->length - 5] = OP(LOCAL_GET, 3, 2);
    f->code[f->length - 4] = OP(ARGUMENT, 4, 0);
    f->code[f->length - 3] = OP(BINARY, 3, 0, 3, 4);
    f->code[f->length - 2] = id == 1 ? OP(MOVE, 5, 0) : OP(BINARY, 5, 0, 0, 3);
    f->code[f->length - 1] = OP(RETURN, 5);
    if (id == 2) {
      f->code[0] = OP(ARGUMENT, 0, 0);
      f->code[1] = OP(LOCAL_GET, 1, 0);
      f->code[2] = OP(BINARY, 2, 0, 0, 1);
      f->code[3] = OP(LOCAL_SET, 0, 2);
      f->code[4] = OP(LOCAL_GET, 5, 0);
      f->code[5] = OP(RETURN, 5);
    }
    for (unsigned pc = 0; pc < f->length; pc++) {
      ZxInstruction *op = f->code + pc;
      uint32_t *args = malloc(op->count * sizeof *args);
      assert(args);
      memcpy(args, op->args, op->count * sizeof *args);
      op->args = args;
    }
    assert(scalar_leaf(NULL, f));
  }
  ZxProgram p = {.functions = functions, .function_count = 3};
  check_symbols(&p);
  unsigned char scalar[] = {1, 1, 1}, numeric[] = {1, 1, 1};
  NativeCalls calls = {.program = &p, .scalar = scalar, .number_result = numeric};
  fputs("%Value = type {i32, double}\n", stdout);
  declarations(stdout);
  for (unsigned id = 0; id < 3; id++) {
    scalar_entry(stdout, functions + id, id, id, 0, 1, &calls);
    body(stdout, functions + id, id, 0, 0, &calls);
    fprintf(stdout,
            "define double @scalar_fixture_%u(ptr %%ctx, double %%x) {\n"
            "  %%r = call double @scalar_zx_%u(ptr %%ctx, ptr null, double %%x)\n"
            "  ret double %%r\n}\n",
            id, id);
  }
}
