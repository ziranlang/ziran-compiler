/* Typed-only guest graphs for native-region execution and size checks. */
#include "../codegen/native/llvm.c"
#include <assert.h>
#include <stdbool.h>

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

static unsigned COUNT = 2305;

static ZxInstruction copied(ZxInstruction instruction) {
  uint32_t *operands = malloc(instruction.count * sizeof *operands);
  assert(operands);
  memcpy(operands, instruction.args, instruction.count * sizeof *operands);
  instruction.args = operands;
  return instruction;
}

static ZxFunction large(unsigned char *parameters, uint32_t arity, uint32_t registers,
                        uint32_t reg, unsigned char type) {
  ZxFunction f = {.arity = arity, .length = COUNT, .registers = registers};
  f.code = calloc(COUNT, sizeof *f.code);
  f.types = calloc(arity + 1 + COUNT, 1);
  uint32_t *move = malloc(2 * sizeof *move);
  assert(f.code && f.types && move);
  move[0] = move[1] = reg;
  memcpy(f.types, parameters, arity + 1);
  for (unsigned pc = 0; pc < COUNT; pc++) {
    f.code[pc] = (ZxInstruction){ZX_OP_MOVE, 2, move};
    f.types[arity + 1 + pc] = type;
  }
  return f;
}

static void wrapper(FILE *out, unsigned id, const char *name, const char *result,
                    const char *parameters, const char *arguments) {
  fprintf(out,
          "define %s @%s(i32 %%depth, ptr %%mem%s) {\n"
          "  %%r = call %s @zx_t%u(i32 %%depth, ptr %%mem%s)\n"
          "  ret %s %%r\n}\n",
          result, name, parameters, result, id, arguments, result);
}

int main(int argc, char **argv) {
#if defined(NATIVE_REGION_DRAFT) && !defined(NATIVE_MAP_FORCED)
  assert(region_bits(1) == 8 && region_bits(256) == 8);
  assert(region_bits(257) == 16 && region_bits(65536) == 16);
  assert(region_bits(65537) == 32 && region_bits(UINT32_MAX) == 32);
#endif
  unsigned requested = 2305;
  if (argc >= 2) {
    requested = (unsigned)strtoul(argv[1], NULL, 10);
  }
  assert(requested >= 1025 && requested <= 100005);
  COUNT = requested > 2305 ? requested : 2305;
  unsigned char root_types[] = {ZX01_I32, ZX01_F64, ZX01_I32, ZX01_I32};
  unsigned char recursive_types[] = {ZX01_I32, ZX01_I32};
  unsigned char convert_types[] = {ZX01_F64, ZX01_I32, 0, ZX01_F64, ZX01_I32, 0};
  unsigned char divide_types[] = {ZX01_I32, ZX01_I32, ZX01_I32};
  ZxInstruction convert[] = {OP(LINE, 99), OP(TYPED_ARGUMENT, 0, 0),
                             OP(TYPED_CONVERT, 1, 5, ZX01_F64, ZX01_I32, 0),
                             OP(RETURN, 1)};
  bool dense = argc == 3 && !strcmp(argv[2], "dense64");
  unsigned function_count = dense ? 11 : 9;
  ZxFunction functions[11] = {0};
  functions[0] = large(root_types, 3, 13, 1, ZX01_I32);
  COUNT = 2305;
  functions[1] = large(recursive_types, 1, 6, 0, ZX01_I32);
  functions[2] = (ZxFunction){
      .arity = 1, .length = 4, .registers = 2, .code = convert, .types = convert_types};
  functions[3] = large(divide_types, 2, 4, 0, ZX01_I32);
  unsigned char void_types[] = {0};
  functions[4] = large(void_types, 0, 1, 0, ZX01_I32);
  unsigned char identities[] = {ZX01_I64, ZX01_F32, ZX01_BOOL, ZX01_F64};
  for (unsigned k = 0; k < 4; k++) {
    unsigned char types[] = {identities[k], identities[k]};
    functions[5 + k] = large(types, 1, 1, 0, identities[k]);
  }
  ZxInstruction *code = functions[0].code;
  code[0] = OP(LINE, 77);
  code[1] = OP(TYPED_ARGUMENT, 0, 0);
  code[2] = OP(TYPED_ARGUMENT, 8, 1);
  code[3] = OP(TYPED_ARGUMENT, 12, 2);
  code[4] = OP(TYPED_CONST, 1, ZX01_I32, 0, 0);
  code[5] = OP(TYPED_CONST, 2, ZX01_I32, 1, 0);
  code[6] = OP(TYPED_CONST, 4, ZX01_I32, 0, 0);
  code[7] = OP(TYPED_CONST, 9, ZX01_I32, 0, 0);
  code[8] = OP(GLOBAL_GET, 6, 0, 0);
  code[127] = OP(TYPED, 1, ZX01_I32, ZX01_ADD, 1, 2);
  code[255] = OP(TYPED, 0, ZX01_I32, ZX01_SUB, 0, 2);
  code[256] = OP(TYPED_COMPARE, 3, ZX01_I32, 1, 0, 9);
  code[257] = OP(BRANCH, 3, 384);
  code[258] = OP(JUMP, 127);
  code[384] = OP(DIRECT, 5, 1, 6);
  code[511] = OP(TYPED_STORE, ZX_STORE_I32, 4, 1);
  code[512] = OP(TYPED_LOAD, 10, ZX_LOAD_I32, 4);
  code[513] = OP(GLOBAL_SET, 0, 0, 10);
  code[640] = OP(DIRECT, 11, 2, 8);
  code[767] = OP(TYPED, 7, ZX01_I32, ZX01_SDIV, 6, 12);
  code[2176] = OP(TYPED, 1, ZX01_I32, ZX01_ADD, 1, 5);
  code[2177] = OP(TYPED, 1, ZX01_I32, ZX01_ADD, 1, 11);
  code[2178] = OP(TYPED, 1, ZX01_I32, ZX01_ADD, 1, 7);
  code[functions[0].length - 1] = OP(RETURN, 1);
  code = functions[1].code;
  code[0] = OP(LINE, 88);
  code[1] = OP(TYPED_ARGUMENT, 0, 0);
  code[2] = OP(TYPED_CONST, 1, ZX01_I32, 1, 0);
  code[3] = OP(TYPED_COMPARE, 2, ZX01_I32, 7, 0, 1);
  code[4] = OP(BRANCH, 2, 128);
  code[5] = OP(RETURN, 1);
  code[128] = OP(TYPED, 3, ZX01_I32, ZX01_SUB, 0, 1);
  code[129] = OP(DIRECT, 4, 1, 3);
  code[255] = OP(TYPED_CONST, 0, ZX01_I32, 99, 0);
  code[1024] = OP(TYPED_ARGUMENT, 0, 0);
  code[2175] = OP(TYPED, 5, ZX01_I32, ZX01_MUL, 0, 4);
  code[COUNT - 1] = OP(RETURN, 5);
  code = functions[3].code;
  code[0] = OP(LINE, 111);
  code[1] = OP(TYPED_ARGUMENT, 0, 0);
  code[2] = OP(TYPED_ARGUMENT, 1, 1);
  code[2300] = OP(TYPED, 2, ZX01_I32, ZX01_SDIV, 0, 1);
  code[2301] = OP(TYPED, 3, ZX01_I32, ZX01_SREM, 0, 1);
  code[2302] = OP(GLOBAL_SET, 0, 0, 3);
  code[COUNT - 1] = OP(RETURN, 2);
  code = functions[4].code;
  code[0] = OP(TYPED_CONST, 0, ZX01_I32, 17, 0);
  code[2303] = OP(GLOBAL_SET, 0, 0, 0);
  code[COUNT - 1] = OP(RETURN, 0);
  for (unsigned k = 5; k < 9; k++) {
    functions[k].code[0] = OP(TYPED_ARGUMENT, 0, 0);
    functions[k].code[COUNT - 1] = OP(RETURN, 0);
  }
  if (dense) {
    COUNT = requested > 2305 ? requested : 2305;
    unsigned char input_types[] = {ZX01_I32, ZX01_I32};
    functions[9] = large(input_types, 1, 65, 0, ZX01_I32);
    functions[9].length = requested;
    uint32_t *arguments = calloc(66, sizeof *arguments);
    assert(arguments);
    arguments[0] = 64;
    arguments[1] = 10;
    for (unsigned k = 0; k < 64; k++) {
      arguments[k + 2] = k;
      functions[9].code[k] = copied(k == 0 ? OP(TYPED_ARGUMENT, 0, 0)
                                           : OP(TYPED_CONST, k, ZX01_I32, k, 0));
    }
    for (unsigned pc = 64; pc < requested - 1; pc++) {
      functions[9].code[pc] = (ZxInstruction){ZX_OP_DIRECT, 66, arguments};
    }
    functions[9].code[requested - 1] = OP(RETURN, 64);
    functions[10].arity = 64;
    functions[10].registers = 64;
    functions[10].length = 128;
    functions[10].code = calloc(128, sizeof *functions[10].code);
    functions[10].types = malloc(65 + 128);
    assert(functions[10].code && functions[10].types);
    memset(functions[10].types, ZX01_I32, 65 + 128);
    for (unsigned k = 0; k < 64; k++) {
      functions[10].code[k] = copied(OP(TYPED_ARGUMENT, k, k));
      if (k) {
        functions[10].code[63 + k] = copied(OP(TYPED, 0, ZX01_I32, ZX01_ADD, 0, k));
      }
    }
    functions[10].code[127] = OP(RETURN, 0);
  }
  unsigned char global_types[] = {ZX01_I32};
  ZxModule module = {.types = global_types};
  ZxProgram program = {.functions = functions,
                       .function_count = function_count,
                       .modules = &module,
                       .module_count = 1};
  unsigned char *selected = typed_functions(&program, NULL);
  for (unsigned k = 0; k < function_count; k++) {
    assert(selected[k]);
  }
  /* Typed region names use the same stable module-local rewrite as managed
   * regions; introducing these helpers must not leak runtime function IDs. */
  char module_name[1][65];
  memset(module_name[0], 'a', 64);
  module_name[0][64] = 0;
  uint32_t ordinals[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  NativeUnitNames names = {
      .program = &program, .modules = module_name, .ordinals = ordinals};
  unsigned char function_refs[9] = {0}, module_refs[1] = {0};
  char *renamed = NULL;
  size_t renamed_size = 0;
  FILE *rename_stream = open_memstream(&renamed, &renamed_size);
  assert(rename_stream);
  native_unit_symbol(rename_stream, &names, "zx_region_3_typed_2176", function_refs,
                     module_refs);
  assert(!fclose(rename_stream));
  assert(strstr(renamed, "@zx_region_u_aaaaaaaa") && strstr(renamed, "_3_typed_2176"));
  free(renamed);
  fputs("%Value = type {i32, double}\n", stdout);
  declarations(stdout);
  for (unsigned k = 0; k < function_count; k++) {
    typed_body(stdout, &program, functions + k, k, NULL);
  }
  wrapper(stdout, 0, "typed_fixture", "i32", ", i32 %n, double %x, i32 %divisor",
          ", i32 %n, double %x, i32 %divisor");
  wrapper(stdout, 3, "typed_divide_fixture", "i32", ", i32 %x, i32 %y",
          ", i32 %x, i32 %y");
  fputs("define void @typed_void(i32 %depth, ptr %mem) {\n"
        "  call void @zx_t4(i32 %depth, ptr %mem)\n  ret void\n}\n",
        stdout);
  for (unsigned k = 5; k < 9; k++) {
    char name[32], parameter[32];
    snprintf(name, sizeof name, "typed_identity_%u", k);
    snprintf(parameter, sizeof parameter, ", %s %%x", typed_ir(identities[k - 5]));
    wrapper(stdout, k, name, typed_ir(identities[k - 5]), parameter, parameter);
  }
  if (dense) {
    wrapper(stdout, 9, "typed_dense", "i32", ", i32 %x", ", i32 %x");
  }
  return 0;
}
