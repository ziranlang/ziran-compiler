/* A focused emitter fixture: the dependency is unchanged while the app's
 * function/module/string indices and own code change. No alternate app runtime. */
#include "../codegen/native/llvm.c"
#include <assert.h>

void zx_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  abort();
}

FILE *host_fopen(const char *path, const char *mode) {
  return fopen(path, mode);
}

FILE *host_tmpfile(void) {
  return tmpfile();
}

void zx_finish_output(FILE *out) {
  assert(!fclose(out));
}

unsigned compiler_ui_features(const ZxProgram *p) {
  (void)p;
  return 0;
}

unsigned char *compiler_native_selection(const ZxProgram *p, const char *digest) {
  (void)p;
  (void)digest;
  return NULL;
}

#define OP(name, ...)                                                                  \
  (ZxInstruction) {                                                                    \
    ZX_OP_##name, sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t), (uint32_t[]) { \
      __VA_ARGS__                                                                      \
    }                                                                                  \
  }

static ZxValue string_value(const char *value) {
  ZxHeap *heap = calloc(1, sizeof *heap);
  assert(heap);
  heap->length = strlen(value);
  heap->text = calloc(heap->length, sizeof *heap->text);
  assert(heap->text);
  for (size_t i = 0; i < heap->length; i++) {
    heap->text[i] = (unsigned char)value[i];
  }
  return (ZxValue){.type = ZX_STRING, .heap = heap};
}

static void check_names(const ZxProgram *program) {
  NativeUnitNames names = native_unit_names(program);
  for (uint32_t m = 0; m < program->module_count; m++) {
    for (uint32_t n = 0; n < m; n++) {
      assert(strcmp(names.modules[m], names.modules[n]));
    }
  }
  char source[] = "; @fn_zx_0 unchanged\n@quoted = constant [8 x i8] c\"@args0xx\"\n"
                  "@fn_zx_0\n@fn_zx_0_extra\n@zx_runtime_id_0\n";
  FILE *input = fmemopen(source, strlen(source), "r");
  char *text = NULL;
  size_t length = 0;
  FILE *output = open_memstream(&text, &length);
  unsigned char *functions = calloc(program->function_count, 1);
  unsigned char *modules = calloc(program->module_count, 1);
  assert(input && output && functions && modules);
  native_unit_rewrite(input, output, &names, functions, modules);
  assert(!fclose(input) && !fclose(output));
  assert(strstr(text, "; @fn_zx_0 unchanged\n"));
  assert(strstr(text, "c\"@args0xx\""));
  assert(strstr(text, "@fn_zx_0_extra\n"));
  assert(strstr(text, "@fn_zxu_") && strstr(text, "@zx_runtime_u_"));
  assert(functions[0] == (NATIVE_UNIT_BODY | NATIVE_UNIT_RUNTIME));
  free(text);
  free(functions);
  free(modules);
  native_unit_names_dispose(&names);
}

int main(int argc, char **argv) {
  assert(argc == 4);
  int changed = atoi(argv[2]);
  const char *mode = argv[3];
  int relocated = changed != 0 && changed != 3;
  uint32_t app_module = relocated ? 1 : 0;
  uint32_t dependency_module = relocated ? 2 : 1;
  uint32_t dependency_string = relocated ? 2 : 1;
  uint32_t dependency_leaf = relocated ? 3 : 2;
  uint32_t literal = relocated ? 6 : 2;
  ZxValue strings[7];
  for (size_t i = 0; i < 7; i++) {
    strings[i] = string_value("unused");
  }
  strings[app_module] = string_value("app.ts");
  strings[dependency_module] = string_value("ziran/dependency/value.ts");
  strings[literal] = string_value("dependency value");
  if (relocated) {
    strings[0] = string_value(!strcmp(mode, "duplicates") ? "ziran/dependency/value.ts"
                                                          : "extra.ts");
  }
  ZxModule modules[3] = {0};
  for (uint32_t i = 0; i < (relocated ? 3u : 2u); i++) {
    modules[i].id = i;
  }
  ZxInstruction app_code[] = {OP(CLOSURE, 0, dependency_leaf),
                              OP(NUMBER, 1, 0, changed ? 0x40100000 : 0x40080000),
                              OP(CALL, 2, 0, 1), OP(RETURN, 2)};
  ZxInstruction string_code[] = {OP(STRING, 0, literal), OP(RETURN, 0)};
  ZxInstruction leaf_code[] = {OP(ARGUMENT, 0, 0),
                               OP(NUMBER, 1, 0, changed == 2 ? 0x40458000 : 0x40450000),
                               OP(ARITH, 2, 0, 0, 1), OP(RETURN, 2)};
  ZxInstruction extra_code[] = {OP(NUMBER, 0, 0, 0x40310000), OP(RETURN, 0)};
  unsigned char parameter = ZX_NUMBER;
  ZxFunction functions[4] = {0};
  functions[0] =
      (ZxFunction){.module = app_module, .registers = 3, .length = 4, .code = app_code};
  functions[dependency_string] = (ZxFunction){
      .module = dependency_module, .registers = 1, .length = 2, .code = string_code};
  functions[dependency_leaf] = (ZxFunction){.module = dependency_module,
                                            .arity = 1,
                                            .locals = 1,
                                            .parameters = &parameter,
                                            .registers = 3,
                                            .length = 4,
                                            .code = leaf_code,
                                            .result = ZX_NUMBER};
  if (relocated) {
    functions[1] =
        (ZxFunction){.module = 0, .registers = 1, .length = 2, .code = extra_code};
  }
  ZxInstruction typed_app[] = {OP(NUMBER, 0, 0, changed ? 0x40100000 : 0x40080000),
                               OP(DIRECT, 1, dependency_leaf, 0), OP(RETURN, 1)};
  ZxInstruction typed_leaf[] = {OP(ARGUMENT, 0, 0),
                                OP(GLOBAL_GET, 1, dependency_module, 0),
                                OP(ARITH, 2, 0, 0, 1), OP(RETURN, 2)};
  unsigned char app_types[] = {ZX01_F64, ZX01_F64, ZX01_F64, ZX01_DYN};
  unsigned char leaf_types[] = {ZX01_F64, ZX01_F64, ZX01_F64,
                                ZX01_F64, ZX01_F64, ZX01_DYN};
  unsigned char global_type = ZX01_F64;
  ZxInstruction direct_app[] = {OP(NUMBER, 1, 0, changed ? 0x40100000 : 0x40080000),
                                OP(DIRECT, 0, dependency_leaf), OP(RETURN, 0)};
  ZxInstruction large_app[] = {OP(NUMBER, 1, 0, changed ? 0x40100000 : 0x40080000),
                               OP(NUMBER, 2, 0, 0xc0140000), /* -5 */
                               OP(DIRECT, 0, dependency_leaf), OP(RETURN, 0)};
  ZxInstruction direct_leaf[] = {
      OP(STRING, 1, literal), OP(NUMBER, 0, 0, changed == 2 ? 0x40458000 : 0x40450000),
      OP(RETURN, 0)};
  ZxInstruction *regions = NULL;
  uint32_t *large_args = NULL;
  uint32_t move[] = {2, 2};
  if (!strcmp(mode, "typed")) {
    functions[0].code = typed_app;
    functions[0].length = 3;
    functions[0].types = app_types;
    functions[dependency_leaf].code = typed_leaf;
    functions[dependency_leaf].types = leaf_types;
    modules[dependency_module].slots = 1;
    modules[dependency_module].types = &global_type;
    /* A code change must invalidate even with identical typed signatures. */
    if (changed == 2) {
      typed_leaf[2].args[1] = 1;
    }
  } else if (!strcmp(mode, "direct") || !strcmp(mode, "large-args")) {
    functions[0].code = direct_app;
    functions[0].length = 3;
    functions[dependency_leaf].code = direct_leaf;
    functions[dependency_leaf].length = 3;
    functions[dependency_leaf].arity = 0;
    if (!strcmp(mode, "large-args")) {
      large_args = calloc(4098, sizeof *large_args);
      assert(large_args);
      large_args[1] = dependency_leaf;
      for (uint32_t i = 2; i < 4098; i++) {
        large_args[i] = i % 2 ? 2 : 1;
      }
      large_app[2] = (ZxInstruction){ZX_OP_DIRECT, 4098, large_args};
      functions[0].code = large_app;
      functions[0].length = 4;
    }
  } else if (!strcmp(mode, "regions")) {
    regions = calloc(2305, sizeof *regions);
    assert(regions);
    memcpy(regions, leaf_code, sizeof(ZxInstruction) * 3);
    for (uint32_t i = 3; i < 2304; i++) {
      regions[i] = (ZxInstruction){ZX_OP_MOVE, 2, move};
    }
    regions[2304] = leaf_code[3];
    functions[dependency_leaf].code = regions;
    functions[dependency_leaf].length = 2305;
  }
  ZxProgram program = {.strings = strings,
                       .string_count = 7,
                       .modules = modules,
                       .module_count = relocated ? 3 : 2,
                       .functions = functions,
                       .function_count = relocated ? 4 : 3};
  unsigned char image_byte = (unsigned char)changed;
  CompilerImage image = {.data = &image_byte, .length = 1};
  check_names(&program);
  /* The runtime check calls module initializers directly, so compile them too. */
  unsigned char *selected = malloc(program.function_count);
  assert(selected);
  memset(selected, 1, program.function_count);
  compiler_llvm_units(argv[1], &program, image, 1, NULL, selected, 0);
  free(regions);
  free(large_args);
  return 0;
}
