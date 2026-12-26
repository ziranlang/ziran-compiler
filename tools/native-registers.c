/* Exercise the native emitter on register aliases and branches that depend
 * on allocation choices. Link with function sections and --gc-sections. */
#include "../codegen/native/llvm.c"
#include <assert.h>

/* The emitter test supplies its host stream; production uses the provider. */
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

static void check_emission(ZxFunction *f, int live) {
  char *ir = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&ir, &size);
  assert(stream);
  body(stream, f, 0, 0, 1, NULL);
  assert(!fclose(stream));
  assert((strstr(ir, "call void @zx_op_BUILTIN(") != NULL) == live);
  assert(!strstr(ir, "call void @zx_op_TYPED_CONVERT("));
  assert(!strstr(ir, "call void @zx_op_CALL("));
  assert(!strstr(ir, "call void @zx_shared_call_value("));
  assert((strstr(ir, "call i32 @zx_byte_string_tag(") != NULL) ==
         (f->code[0].args[1] == ZX_BUILTIN_IS_BYTES));
  assert(strstr(ir, "uitofp i32 %res0 to double"));
  free(ir);
}

static void check_same(ZxFunction *f, int fused) {
  char *ir = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&ir, &size);
  assert(stream);
  body(stream, f, 0, 0, 1, NULL);
  assert(!fclose(stream));
  const char *compare = strstr(ir, "call i32 @zx_same_tagged(");
  const char *builtin = strstr(ir, "call void @zx_op_BUILTIN(");
  assert((compare != NULL) == fused);
  assert(builtin);
  if (fused) {
    int live = f->code[3].args[0] == 0 && f->code[2].args[0] != 0;
    assert((builtin < compare) == live);
    const char *line = strstr(ir, "call void @zx_set_line(");
    assert(line && line < builtin && (line < compare) == live);
  }
  /* Equal-length strings beyond the short span still use the builtin. */
  assert(strstr(ir,
                fused ? "call void @zx_op_CALL(" : "call void @zx_shared_call_value("));
  free(ir);
}

static void check_outline(void) {
  enum { count = 2304 };

  ZxInstruction *code = calloc(count + 2, sizeof *code);
  assert(code);
  uint32_t move[] = {0, 1}, ret[] = {0}, back[] = {0};
  for (unsigned i = 0; i < count; i++) {
    code[i] = (ZxInstruction){ZX_OP_MOVE, 2, move};
  }
  code[count] = (ZxInstruction){ZX_OP_RETURN, 1, ret};
  ZxFunction f = {.code = code, .length = count + 1, .registers = 2};
  for (unsigned loop = 0; loop < 2; loop++) {
    char *ir = NULL;
    size_t size = 0;
    FILE *stream = open_memstream(&ir, &size);
    assert(stream);
    body(stream, &f, 9, 0, 1, NULL);
    assert(!fclose(stream));
    assert(strstr(ir, "define internal i64 @zx_region_9_0("));
    assert(strstr(ir, "@zx_region_9_table = private constant ["));
    /* The return may name either side of the last copy. */
    assert(strstr(ir, "ret i64 4294967296") || strstr(ir, "ret i64 4294967297"));
    assert(!strstr(ir, "@zx_init_"));
    assert(!strstr(ir, "optnone") && !strstr(ir, "optsize"));
    free(ir);
    code[count] = (ZxInstruction){ZX_OP_JUMP, 1, back};
    code[count + 1] = (ZxInstruction){ZX_OP_RETURN, 1, ret};
    f.length = count + 2;
  }
  /* The small-function path remains ordinary native code. */
  f.length = 16;
  code[f.length - 1] = (ZxInstruction){ZX_OP_RETURN, 1, ret};
  char *ir = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&ir, &size);
  assert(stream);
  body(stream, &f, 9, 0, 1, NULL);
  assert(!fclose(stream));
  assert(!strstr(ir, "@zx_region_"));
  free(ir);
  free(code);
}

static void check_same_operands(void) {
  ZxInstruction code[] = {OP(LINE, 1), OP(BUILTIN, 0, ZX_BUILTIN_SAME_VALUE),
                          OP(CALL, 1, 0, 1, 2), OP(RETURN, 1)};
  ZxFunction f = {.code = code, .length = 4, .registers = 3};
  check_same(&f, 1);
  code[2] = OP(CALL, 2, 0, 1, 2);
  check_same(&f, 1);
  code[3] = OP(RETURN, 0);
  check_same(&f, 1); /* Keep the live builtin before the comparison. */
  code[2] = OP(CALL, 0, 0, 1, 2);
  check_same(&f, 1);
  code[2] = OP(CALL, 0, 0, 0, 2);
  check_same(&f, 0); /* The builtin itself is an argument. */
  code[2] = OP(CALL, 0, 0, 1);
  check_same(&f, 0);
  code[2] = OP(CALL, 0, 0, 1, 2);
  code[0] = OP(BRANCH, 1, 2);
  check_same(&f, 0); /* Another edge can supply a different callee. */
}

static void check_argument_copies(void) {
  unsigned char scalar[] = {0, 0};
  ZxInstruction ret[] = {OP(RETURN, 0)};
  for (unsigned test = 0; test < 3; test++) {
    uint32_t count = test == 0 ? 1 : test == 1 ? 64 : 4096;
    uint32_t *args = calloc(count + 2, sizeof *args);
    assert(args);
    args[1] = 1;
    for (uint32_t k = 0; k < count; k++) {
      args[k + 2] = k % 3;
    }
    ZxInstruction code[] = {{ZX_OP_DIRECT, count + 2, args}, OP(RETURN, 0)};
    ZxFunction functions[] = {{.code = code, .length = 2, .registers = 3},
                              {.code = ret, .length = 1, .registers = 1}};
    ZxProgram program = {.functions = functions, .function_count = 2};
    char *ir = NULL, *bindings = NULL;
    size_t size = 0, binding_size = 0;
    FILE *stream = open_memstream(&ir, &size);
    FILE *binding_stream = open_memstream(&bindings, &binding_size);
    assert(stream && binding_stream);
    NativeCalls calls = {
        .program = &program, .scalar = scalar, .unit_bindings = binding_stream};
    body(stream, functions, 0, 0, 1, &calls);
    assert(!fclose(stream) && !fclose(binding_stream));
    /* The call names its words. However many arguments it has, the site stays
     * one line, and one table holds the operands in order. */
    char site[160];
    snprintf(
        site, sizeof site,
        "  call void @zx_shared_call_direct(ptr %%ctx, ptr %%regs, ptr getelementptr "
        "(i32, ptr @args0, i32 0), i32 %u, i32 ",
        count + 2);
    const char *call = strstr(ir, site);
    const char *target = call ? strstr(call, ", ptr @fn_zx_1)\n") : NULL;
    assert(target && target < strchr(call, '\n'));
    assert(!strstr(target, "call void @zx_shared_call_"));
    assert(!strstr(ir, "@zx_shared_arguments(") && !strstr(ir, "@zx_value_copy("));
    char *table = NULL;
    size_t table_size = 0;
    FILE *expected = open_memstream(&table, &table_size);
    assert(expected);
    fprintf(expected, "@args0 = hidden constant [%u x i32] [i32 0,i32 1", count + 2);
    for (uint32_t k = 0; k < count; k++) {
      fprintf(expected, ",i32 %u", k % 3);
    }
    fputs("]\n", expected);
    assert(!fclose(expected));
    const char *found = strstr(bindings, table);
    assert(found && !strstr(found + 1, "@args0 ="));
    free(table);
    free(bindings);
    free(ir);
    free(args);
  }
}

static void check_storage_read(ZxFunction *f, const NativeCalls *calls, int fused,
                               int live) {
  char *ir = NULL;
  size_t size = 0;
  FILE *stream = open_memstream(&ir, &size);
  assert(stream);
  body(stream, f, 0, 0, 1, calls);
  assert(!fclose(stream));
  int builtin = f->code[1].op == ZX_OP_BUILTIN;
  int unit = builtin && f->code[1].args[1] == ZX_BUILTIN_UNIT_AT;
  const char *read =
      strstr(ir, unit ? "call i1 @zx_stored_unit(" : "call i1 @zx_stored_length(");
  const char *key =
      strstr(ir, builtin ? "call void @zx_op_BUILTIN(" : "call void @zx_op_STRING(");
  if (!key) {
    /* A constant inside the image can be copied in place. */
    key = strstr(ir, "call void @zx_load_string(");
  }
  assert(key);
  if (builtin) {
    assert(strstr(key, fused ? "call void @zx_op_CALL("
                             : "call void @zx_shared_call_value("));
  } else {
    /* Known property names can use a cached field slot. */
    assert(strstr(key, "call void @zx_op_GET(") ||
           strstr(key, "call void @zx_field_get("));
  }
  assert((read != NULL) == fused);
  if (fused) {
    assert((key < read) == live);
    const char *line = strstr(ir, "call void @zx_set_line(");
    assert(line && line < key && (line < read) == live);
    if (f->code[f->length - 2].op == ZX_OP_TYPED_UNBOX) {
      assert((strstr(ir, "call void @zx_op_TYPED_UNBOX(") == NULL) == builtin);
    }
    if (f->code[2].op == ZX_OP_MOVE) {
      const char *copy = strstr(ir, "call void @zx_value_copy(ptr %d2, ptr %a2)");
      assert(!copy || copy < read); /* A copy nobody reads disappears. */
    }
  }
  free(ir);
}

static void check_length_operands(void) {
  uint16_t units[] = {'l', 'e', 'n', 'g', 't', 'h'};
  ZxHeap text = {.length = 6, .text = units};
  ZxValue key = {.type = ZX_STRING, .heap = &text};
  ZxProgram program = {.strings = &key, .string_count = 1};
  NativeCalls calls = {.program = &program};
  ZxInstruction code[] = {OP(LINE, 1), OP(STRING, 0, 0), OP(GET, 0, 1, 0),
                          OP(RETURN, 0)};
  ZxFunction f = {.code = code, .length = 4, .registers = 3};
  check_storage_read(&f, &calls, 1, 0); /* Result replaces key. */
  code[2] = OP(GET, 1, 1, 0);
  check_storage_read(&f, &calls, 1, 1); /* Result replaces receiver, key survives. */
  code[3] = OP(RETURN, 1);
  check_storage_read(&f, &calls, 1, 0);
  check_storage_read(&f, NULL, 0, 0);
  program.string_count = 0;
  check_storage_read(&f, &calls, 0, 0); /* Guest snapshot has no constants. */
  program.string_count = 1;
  units[5] = 'H';
  check_storage_read(&f, &calls, 0, 0);
  units[5] = 'h';
  code[2] = OP(GET, 1, 0, 0);
  check_storage_read(&f, &calls, 0, 0); /* Key is also the receiver. */
  code[2] = OP(GET, 1, 1, 0);
  code[0] = OP(BRANCH, 2, 2);
  check_storage_read(&f, &calls, 0, 0); /* A branch can supply a different key. */

  ZxInstruction copied[] = {OP(LINE, 2),      OP(STRING, 0, 0),   OP(MOVE, 2, 1),
                            OP(GET, 1, 2, 0), OP(UNARY, 0, 2, 1), OP(RETURN, 2)};
  f.code = copied;
  f.length = 6;
  check_storage_read(&f, &calls, 1, 0); /* Copy survives a write to its source. */
  copied[4] = OP(UNARY, 0, 2, 0);
  check_storage_read(&f, &calls, 1, 1); /* Unary reads the key before replacing it. */
  copied[3] = OP(GET, 0, 2, 0);
  check_storage_read(&f, &calls, 1, 0); /* Destination replaces the key. */
  copied[2] = OP(MOVE, 2, 0);
  check_storage_read(&f, &calls, 0, 0);
  copied[2] = OP(MOVE, 0, 1);
  check_storage_read(&f, &calls, 0, 0);
  copied[2] = OP(MOVE, 2, 1);
  copied[0] = OP(BRANCH, 1, 2);
  check_storage_read(&f, &calls, 0, 0);
  copied[0] = OP(BRANCH, 1, 3);
  check_storage_read(&f, &calls, 0, 0);
  copied[0] = OP(LINE, 2);
  copied[4] = OP(TYPED_UNBOX, 1, ZX01_F64, 0);
  check_storage_read(&f, &calls, 1, 0); /* A property can return any type. */
}

static void check_length_builtin(void) {
  ZxInstruction code[] = {OP(LINE, 1), OP(BUILTIN, 0, ZX_BUILTIN_LENGTH_OF),
                          OP(CALL, 1, 0, 1), OP(RETURN, 0)};
  ZxFunction f = {.code = code, .length = 4, .registers = 3};
  check_storage_read(&f, NULL, 1, 1); /* Overwrite the argument, keep the callee. */
  code[2] = OP(CALL, 0, 0, 1);
  check_storage_read(&f, NULL, 1, 0);
  code[2] = OP(CALL, 0, 0);
  check_storage_read(&f, NULL, 0, 0);
  code[2] = OP(CALL, 0, 0, 1, 2);
  check_storage_read(&f, NULL, 0, 0);
  code[2] = OP(CALL, 1, 0, 0);
  check_storage_read(&f, NULL, 0, 0);
  code[2] = OP(CALL, 0, 2, 1);
  check_storage_read(&f, NULL, 0, 0);

  ZxInstruction copied[] = {
      OP(LINE, 2),       OP(BUILTIN, 0, ZX_BUILTIN_LENGTH_OF), OP(MOVE, 2, 1),
      OP(CALL, 1, 0, 2), OP(TYPED_UNBOX, 0, ZX01_F64, 1),      OP(RETURN, 0)};
  f.code = copied;
  f.length = 6;
  check_storage_read(&f, NULL, 1, 0); /* The builtin always produces a number. */
  copied[2] = OP(MOVE, 2, 0);
  check_storage_read(&f, NULL, 0, 0);
  copied[2] = OP(MOVE, 0, 1);
  check_storage_read(&f, NULL, 0, 0);
  copied[2] = OP(MOVE, 2, 1);
  copied[0] = OP(BRANCH, 1, 2);
  check_storage_read(&f, NULL, 0, 0);
  copied[0] = OP(BRANCH, 1, 3);
  check_storage_read(&f, NULL, 0, 0);
}

static void check_unit_builtin(void) {
  ZxInstruction code[] = {OP(LINE, 3), OP(BUILTIN, 0, ZX_BUILTIN_UNIT_AT),
                          OP(CALL, 1, 0, 1, 2), OP(RETURN, 0)};
  ZxFunction f = {.code = code, .length = 4, .registers = 4};
  check_storage_read(&f, NULL, 1, 1); /* The text register receives the result. */
  code[2] = OP(CALL, 2, 0, 1, 2);
  check_storage_read(&f, NULL, 1, 1); /* The index register receives the result. */
  code[2] = OP(CALL, 0, 0, 1, 2);
  check_storage_read(&f, NULL, 1, 0);
  code[2] = OP(CALL, 0, 0, 1);
  check_storage_read(&f, NULL, 0, 0);
  code[2] = OP(CALL, 0, 0, 1, 0);
  check_storage_read(&f, NULL, 0, 0); /* The index is the builtin itself. */
  code[2] = OP(CALL, 0, 0, 0, 1);
  check_storage_read(&f, NULL, 0, 0);
  ZxInstruction copied[] = {
      OP(LINE, 4),          OP(BUILTIN, 0, ZX_BUILTIN_UNIT_AT), OP(MOVE, 3, 1),
      OP(CALL, 2, 0, 3, 2), OP(TYPED_UNBOX, 0, ZX01_F64, 2),    OP(RETURN, 0)};
  f.code = copied;
  f.length = 6;
  check_storage_read(&f, NULL, 1, 0);
  copied[0] = OP(BRANCH, 1, 3);
  check_storage_read(&f, NULL, 0, 0); /* Another edge can supply the callee. */
}

/* Executed by native-regions.py with the real optimized generated CFG. The
 * first pass skips the flag write, then a backward edge enters another region.
 * A forward edge and two aliases straddle region boundaries. */
static void region_fixture(FILE *out) {
  enum { count = 2304 };

  ZxInstruction *code = calloc(count + 1, sizeof *code);
  assert(code);
  uint32_t move[] = {0, 1}, ret[] = {1};
  for (unsigned i = 0; i < count; i++) {
    code[i] = (ZxInstruction){ZX_OP_MOVE, 2, move};
  }
  code[0] = OP(JUMP, 256);
  code[128] = OP(BOOLEAN, 3, 1);
  code[255] = OP(MOVE, 1, 0);
  code[511] = OP(BRANCH, 2, 640);
  code[640] = OP(SET, 0, 2, 1);
  code[767] = OP(BRANCH, 3, 128);
  code[1024] = OP(CALL, 0, 1);
  code[1150] = OP(NUMBER, 4, 0, 0x40450000); /* 42 */
  code[1151] = OP(UNARY, 4, 3, 4);
  code[1152] = OP(TYPED_CONVERT, 4, 5, ZX01_F64, ZX01_I32, 4);
  code[count] = (ZxInstruction){ZX_OP_RETURN, 1, ret};
  ZxFunction f = {.code = code, .length = count + 1, .registers = 5};
  compiler_llvm_body(out, &f, 9);
  free(code);
  uint32_t *args = calloc(4098, sizeof *args);
  assert(args);
  args[1] = 11;
  for (uint32_t k = 0; k < 4096; k++) {
    args[k + 2] = k % 5;
  }
  ZxInstruction direct[] = {{ZX_OP_DIRECT, 4098, args}, OP(RETURN, 0)};
  ZxInstruction result[] = {OP(RETURN, 0)};
  ZxFunction functions[12] = {0};
  functions[10] = (ZxFunction){.code = direct, .length = 2, .registers = 5};
  functions[11] = (ZxFunction){.code = result, .length = 1, .registers = 1};
  ZxProgram program = {.functions = functions, .function_count = 12};
  unsigned char scalar[12] = {0};
  NativeCalls calls = {.program = &program, .scalar = scalar};
  body(out, functions + 10, 10, 0, 1, &calls);
  body(out, functions + 11, 11, 0, 0, &calls);
  free(args);
}

/* A body too long to search keeps its values. */
static void check_long_search(void) {
  static ZxInstruction code[DEAD_STEPS + 2];
  static uint32_t clear[] = {2, 1}, result[] = {2};
  for (uint32_t i = 0; i <= DEAD_STEPS; i++) {
    code[i] = (ZxInstruction){.op = ZX_OP_CLEAR, .count = 2, .args = clear};
  }
  code[DEAD_STEPS + 1] =
      (ZxInstruction){.op = ZX_OP_RETURN, .count = 1, .args = result};
  ZxFunction f = {.code = code, .length = DEAD_STEPS + 2, .registers = 3};
  assert(!register_dead_after(&f, 0, 1));
  assert(register_dead_after(&f, 8, 1));
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--region-fixture")) {
    region_fixture(stdout);
    return 0;
  }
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
  code[0] = OP(BUILTIN, 1, ZX_BUILTIN_IS_BYTES);
  check_emission(&f, 1);
  code[6] = OP(MOVE, 1, 2);
  check_emission(&f, 0);
  code[6] = OP(RETURN, 2);
  code[4] = OP(CALL, 1, 2, 1);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(TYPED_STORE, 0, 1, 2);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(TYPED_CONVERT, 1, 5, ZX01_F64, ZX01_I32, 1);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(GET, 1, 1, 2);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(GET, 1, 2, 1);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(GET, 1, 2, 0);
  assert(register_dead_after(&f, 2, 1));
  code[4] = OP(SET, 1, 2, 0);
  assert(!register_dead_after(&f, 2, 1));
  code[4] = OP(METHOD, 1, 2, 0, 1);
  assert(!register_dead_after(&f, 2, 1));
  /* A loop keeps a value only when one of its turns reads it. */
  code[4] = OP(JUMP, 3);
  assert(register_dead_after(&f, 2, 1));
  code[3] = OP(BRANCH, 1, 6);
  assert(!register_dead_after(&f, 4, 1));
  code[3] = OP(BRANCH, 2, 6);
  code[4] = OP(RETURN, 2);
  assert(register_dead_after(&f, 2, 1));
  code[3] = OP(BRANCH, 1, 6);
  assert(!register_dead_after(&f, 2, 1));
  code[3] = OP(BRANCH, 2, 4);
  check_long_search();
  check_same_operands();
  check_outline();
  check_argument_copies();
  check_length_operands();
  check_length_builtin();
  check_unit_builtin();
  puts("PASS native register liveness, tag conversion, byte strings and storage "
       "equality, lengths and code units");
  return 0;
}
