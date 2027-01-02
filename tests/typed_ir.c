/* The optimizer and writer must agree at both sides of the long count escape.
 * Build with cc -std=c11 -O2 tests/typed_ir.c -lm and run the resulting executable. */
#include "../codegen/ir_builder.h"
#include "../codegen/ir_pack.h"
#include "../codegen/ir_link.h"
#include "../codegen/ir_optimize.h"
#include <assert.h>
#include <setjmp.h>

_Static_assert(sizeof(IrOp) <= sizeof(uint32_t *) + 16, "IR operation index grew");
static jmp_buf rejected;

_Noreturn void zx_error(const char *message, ...) {
  (void)message;
  longjmp(rejected, 1);
}

static void truncated(const uint32_t *words, size_t length, int block) {
  IrCursor cursor = {words, words + length};
  uint32_t op, type, n;
  if (!setjmp(rejected)) {
    if (block) {
      ir_read_block(&cursor, &type, &n);
    } else {
      ir_read_op(&cursor, &op, &type, &n);
    }
    abort();
  }
}

static void invalid(const IrIndex *index, const IrOp *op) {
  if (!setjmp(rejected)) {
    ir_check_terminator(index, 0, op);
    abort();
  }
}

static void edges(void) {
  uint32_t types[] = {ZX01_I32, ZX01_I32};
  IrBlock blocks[] = {{0}, {.params = 2, .first = 1, .types = types}};
  IrOp condition = {.type = ZX01_BOOL};
  uint32_t owners[] = {0, 1, 1}, defs[] = {0, UINT32_MAX, UINT32_MAX};
  IrIndex index = {blocks, &condition, defs, owners, 2, 3};
  uint32_t args[] = {0, 1, 2, 1, 2, 1, 2, 2, 1};
  IrOp branch = {.op = ZX01_BRANCH, .a = args, .n = 9};
  ir_check_terminator(&index, 1, &branch);
  for (unsigned i = 0; i < 9; ++i) {
    uint32_t old = args[i];
    args[i] = UINT32_MAX;
    invalid(&index, &branch);
    args[i] = old;
  }
  args[8] = 0;
  invalid(&index, &branch);
  args[8] = 1;
  args[1] = 0;
  invalid(&index, &branch);
  args[1] = 1;
  for (branch.n = 0; branch.n < 9; branch.n++) {
    invalid(&index, &branch);
  }
}

static void inferred_blocks(void) {
  IrWords body = {0}, types = {0};
  IrBuilder b = ir_begin_body(&body, &types, ZX01_I32, 2);
  uint32_t first = ir_open_block(&b, 0, 2);
  if (!setjmp(rejected)) {
    ir_parameter(&b, first + 1, ZX01_I32);
    abort();
  }
  ir_parameter(&b, first, ZX01_I32);
  if (!setjmp(rejected)) {
    ir_return(&b, first);
    abort();
  }
  ir_parameter(&b, first + 1, ZX01_I32);
  uint32_t sum = ir_arithmetic(&b, ZX01_ADD, first, first + 1);
  IrEdgeSlots slots = ir_end_block(&b, ZX01_SCOPE_EXIT, 0, 1, 1, 0, 0);
  slots.yes[0] = sum;
  uint32_t arg = ir_open_block(&b, 1, 1);
  if (!setjmp(rejected)) {
    ir_parameter(&b, first, ZX01_I32);
    abort();
  }
  ir_parameter(&b, arg, ZX01_I32);
  ir_return(&b, arg);
  assert(ir_finish(&b) == 4 && arg == 3);
  free(body.words);
  free(types.words);
}

static void builder(void) {
  IrWords body = {0}, types = {0};
  uint32_t params[] = {ZX01_I32, ZX01_I32};
  IrSignature sig[] = {{params, 2}, {params, 2}, {params, 1}};
  IrBuilder b = ir_begin(&body, &types, ZX01_I32, sig, 3);
  uint32_t x = ir_position(&b, 0);
  uint32_t sum = ir_arithmetic(&b, ZX01_ADD, x, x + 1);
  uint32_t test = ir_constant(&b, ZX01_BOOL, 1);
  ir_transfer(&b, UINT32_MAX, (IrEdge){1, 2, (uint32_t[]){sum, x}}, (IrEdge){0});
  uint32_t y = ir_position(&b, 1);
  ir_transfer(&b, test, (IrEdge){1, 2, (uint32_t[]){y + 1, y}}, (IrEdge){2, 1, &y});
  uint32_t z = ir_position(&b, 2);
  ir_return(&b, z);
  assert(ir_finish(&b) == 7);
  assert(body.words[0] == 3 && types.words[z] == ZX01_I32);
  free(body.words);
  free(types.words);
}

/* Independent 12-byte add block from docs/zx/image.md. */
static void vector(void) {
  IrWords body = {0}, types = {0}, packed = {0};
  uint32_t params[] = {ZX01_I32, ZX01_I32};
  IrSignature sig = {params, 2};
  IrBuilder b = ir_begin(&body, &types, ZX01_I32, &sig, 1);
  ir_position(&b, 0);
  ir_return(&b, ir_arithmetic(&b, ZX01_ADD, 0, 1));
  uint32_t values = ir_finish(&b);
  assert(values == 3);
  ir_pack(&packed, &body);
  const uint32_t expected[] = {1, 0x02040402, 0x0001820c, 0x00024052};
  assert(packed.size == 4 && !memcmp(packed.words, expected, sizeof expected));
  static const uint32_t frozen[] = {
      1,        2, ZX01_I32,
      ZX01_I32, 2, (2u << 16) | (ZX01_I32 << 8) | ZX01_ADD,
      0,        1, (1u << 16) | ZX01_RETURN,
      2};
  packed.size = 0;
  ir_pack_words(&packed, frozen, sizeof frozen / sizeof *frozen);
  assert(packed.size == 4 && !memcmp(packed.words, expected, sizeof expected));
  IrWords alias = body;
  if (!setjmp(rejected)) {
    ir_pack(&alias, &body);
    abort();
  }
  free(packed.words);
  free(types.words);
  free(body.words);
}

static void memory(void) {
  IrWords body = {0}, types = {0};
  IrSignature sig = {0};
  IrBuilder b = ir_begin(&body, &types, ZX01_I64, &sig, 1);
  ir_position(&b, 0);
  uint32_t bytes = ir_constant(&b, ZX01_I32, 8);
  uint32_t addr = ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_ALLOC, &bytes, 1);
  uint32_t value = ir_constant(&b, ZX01_I64, UINT64_MAX);
  ir_memory(&b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){addr, value}, 2);
  uint32_t loaded = ir_memory(&b, ZX01_LOAD, ZX_LOAD_I64, &addr, 1);
  ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_FREE, &addr, 1);
  ir_return(&b, loaded);
  uint32_t count = ir_finish(&b);
  assert(count == 4 && types.words[loaded] == ZX01_I64);
  free(body.words);
  free(types.words);
  if (!setjmp(rejected)) {
    uint32_t args[3];
    ir_memory_shape(ZX01_LOAD, ZX_LOAD_KINDS, 1, args);
    abort();
  }
}

static void malformed_value(const IrIndex *index, IrOp op) {
  if (!setjmp(rejected)) {
    if (op.op == ZX01_INTRINSIC) {
      ir_check_intrinsic(index, &op, NULL);
    } else {
      ir_check_value(index, &op);
    }
    abort();
  }
}

static void dynamic_values(void) {
  uint32_t defs[] = {0, 1, 2, 3, 4, 5}, args[] = {0, 1}, source = 0;
  IrOp ops[] = {{.type = ZX01_TEXT},
                {.op = ZX01_BOX, .type = ZX01_DYN, .a = &source, .n = 1},
                {.op = ZX01_CAPTURE, .type = ZX01_CELL},
                {.op = ZX01_NEW, .type = ZX01_CELL},
                {.type = ZX01_I64},
                {.op = ZX01_NULL, .type = ZX01_DYN}};
  IrIndex index = {.ops = ops, .defs = defs, .values = 6};
  IrOp op = {.op = ZX01_BOX, .type = ZX01_DYN, .a = args, .n = 1};
  ir_check_value(&index, &op);
  for (args[0] = 1; args[0] <= 4; args[0]++) {
    malformed_value(&index, op);
  }
  op.op = ZX01_UNBOX;
  op.type = ZX01_TEXT;
  malformed_value(&index, op);
  args[0] = 1;
  ir_check_value(&index, &op);
  op.type = ZX01_BYTES;
  malformed_value(&index, op);
  ops[1].op = ZX01_INTRINSIC;
  source = ZX01_COMPAT_ARRAY;
  op.type = ZX01_ARRAY;
  ir_check_value(&index, &op);
  op.type = ZX01_OBJECT;
  malformed_value(&index, op);
  op.type = ZX01_BOOL;
  ir_check_value(&index, &op);
  args[0] = 2;
  op.op = ZX01_SET;
  op.n = 2;
  op.type = ZX01_VOID;
  ir_check_value(&index, &op);
  op.op = ZX01_RENEW;
  malformed_value(&index, op);
  args[0] = 3;
  ir_check_value(&index, &op);
  args[1] = 4;
  malformed_value(&index, op);
  op.op = ZX01_ARGUMENT;
  op.type = ZX01_DYN;
  malformed_value(&index, op);
  args[0] = 0;
  ir_check_value(&index, &op);
  op.op = ZX01_NULL;
  malformed_value(&index, op);
  op.op = ZX01_INTRINSIC;
  args[0] = ZX01_COMPAT_OBJECT;
  malformed_value(&index, op);
  args[0] = ZX01_COMPAT_ARRAY;
  malformed_value(&index, op);
  args[1] = 1;
  ir_check_intrinsic(&index, &op, NULL);
  op.n = 0;
  malformed_value(&index, op);
}

static void scalars(void) {
  uint32_t params[] = {ZX01_I32, ZX01_I64, ZX01_BOOL, ZX01_F64};
  uint32_t defs[] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX}, owner[4] = {0};
  IrBlock block = {.params = 4, .types = params};
  IrIndex index = {&block, NULL, defs, owner, 1, 4};
  uint32_t args[] = {0, 0, 0};
  IrOp op = {.op = ZX01_ADD, .type = ZX01_I32, .a = args, .n = 2};
  ir_check_value(&index, &op);
  args[1] = 1;
  malformed_value(&index, op);
  op.op = ZX01_DIV;
  args[1] = 0;
  malformed_value(&index, op);
  op.op = ZX01_COMPARE;
  op.n = 3;
  op.type = ZX01_BOOL;
  args[0] = 10;
  malformed_value(&index, op);
  args[1] = args[2] = 3;
  ir_check_value(&index, &op);
  op.op = ZX01_CONST;
  op.n = 1;
  malformed_value(&index, op);
  op.type = ZX01_F64;
  malformed_value(&index, op);
  op.op = ZX01_CONVERT;
  op.n = 2;
  args[0] = 9;
  args[1] = 1;
  malformed_value(&index, op);
  args[0] = 4;
  ir_check_value(&index, &op);
  op.n = 0;
  malformed_value(&index, op);
}

static void invalid_reference(const IrIndex *index, const IrDeclarations *decl,
                              const IrOp *op) {
  if (!setjmp(rejected)) {
    if (op && op->op == ZX01_INTRINSIC) {
      ir_check_intrinsic(index, op, decl);
    } else if (op) {
      ir_check_call(index, decl, op);
    } else {
      ir_check_function(index, decl);
    }
    abort();
  }
}

static void references(void) {
  ZxFunction functions[3] = {{0}, {0}, {.captures = 1}};
  ZxModule module = {0};
  ZxProgram program = {.function_count = 3,
                       .functions = functions,
                       .module_count = 1,
                       .modules = &module};
  uint32_t words[] = {0, ZX01_VOID, 0, 1, ZX01_I32, ZX01_I32, 0};
  uint32_t offsets[] = {0, 3, 0, 3};
  IrDeclarations decl = {&program, words, offsets, 4, 1, 0, 0};
  uint32_t defs[] = {UINT32_MAX, 1}, owners[] = {0, 0}, params[] = {ZX01_I32};
  uint32_t args[] = {1, 0};
  IrOp ops[] = {{.op = ZX01_RETURN, .n = 1, .a = args + 1}, {.type = ZX01_CELL}};
  IrBlock entry = {.params = 1, .types = params, .count = 1};
  IrIndex index = {&entry, ops, defs, owners, 1, 2};
  ir_check_function(&index, &decl);
  IrOp op = {.op = ZX01_CALL, .type = ZX01_I32, .n = 2, .a = args};
  ir_check_call(&index, &decl, &op);
  args[0] = 3;
  ir_check_call(&index, &decl, &op);
  args[0] = 4;
  invalid_reference(&index, &decl, &op);
  args[0] = 0;
  invalid_reference(&index, &decl, &op);
  args[0] = 1;
  args[1] = 1;
  invalid_reference(&index, &decl, &op);
  invalid_reference(&index, &decl, NULL);
  args[0] = 2;
  op.op = ZX01_CLOSURE;
  op.type = ZX01_FN;
  ir_check_call(&index, &decl, &op);
  args[1] = 0;
  invalid_reference(&index, &decl, &op);
  op.n = 1;
  invalid_reference(&index, &decl, &op);
  params[0] = ZX01_DYN;
  uint32_t operands[] = {ZX01_COMPAT_UNARY, 1, 0, 1};
  op = (IrOp){.op = ZX01_INTRINSIC, .type = ZX01_DYN, .n = 4, .a = operands};
  ir_check_intrinsic(&index, &op, &decl);
  operands[3] = 2;
  invalid_reference(&index, &decl, &op);
  operands[3] = 0;
  invalid_reference(&index, &decl, &op);
  operands[0] = ZX01_COMPAT_OBJECT;
  op.n = 3;
  invalid_reference(&index, &decl, &op);
  program.string_count = 2;
  ir_check_intrinsic(&index, &op, &decl);
}

static void globals(void) {
  unsigned char types[] = {ZX01_I32};
  ZxExport exported = {.slot = 0};
  ZxModule modules[] = {{.init = 0},
                        {.slots = 1, .types = types, .exports = &exported}};
  ZxProgram p = {.modules = modules, .module_count = 2, .string_count = 1};
  uint32_t words[] = {0, ZX01_VOID, 0}, offset = 0, args[] = {1, 0, 0};
  IrDeclarations decl = {&p, words, &offset, 1, 0, 0, 0};
  IrOp ops[] = {{.op = ZX01_GLOBAL_GET, .type = ZX01_I32, .n = 2, .a = args},
                {.op = ZX01_RETURN}};
  IrBlock entry = {.count = 2};
  uint32_t def = 0;
  IrIndex index = {
      .blocks = &entry, .ops = ops, .block_count = 1, .values = 1, .defs = &def};
  invalid_reference(&index, &decl, NULL);
  modules[1].export_count = 1;
  ir_check_function(&index, &decl);
  args[1] = 1;
  invalid_reference(&index, &decl, NULL);
  args[1] = 0;
  ops[0].type = ZX01_BOOL;
  invalid_reference(&index, &decl, NULL);
  ops[0] = (IrOp){.op = ZX01_STRING, .type = ZX01_TEXT, .a = args, .n = 1};
  invalid_reference(&index, &decl, NULL);
  args[0] = 0;
  ir_check_function(&index, &decl);
  ops[0].op = ZX01_CAPTURE;
  invalid_reference(&index, &decl, NULL);
  ops[0].op = ZX01_ARGUMENT;
  invalid_reference(&index, &decl, NULL);
  words[2] = 1;
  ir_check_function(&index, &decl);
  words[2] = 2;
  ir_check_function(&index, &decl);
  words[2] = 3;
  invalid_reference(&index, &decl, NULL);
}

static void invalid_modules(const ZxProgram *p, IrWords *scratch) {
  if (!setjmp(rejected)) {
    ir_check_modules(p, scratch);
    abort();
  }
}

static void module_names(void) {
  /* Equal low bits force collisions. Two distinct slots may share a name
   * only if the slots belong to different modules. */
  uint16_t a[] = {'a'}, b[] = {'e'}, duplicate[] = {'a'}, nul[] = {'a', 0};
  ZxHeap heaps[] = {{.text = a, .length = 1},
                    {.text = b, .length = 1},
                    {.text = duplicate, .length = 1},
                    {.text = nul, .length = 2}};
  ZxValue strings[4];
  for (unsigned i = 0; i < 4; i++) {
    strings[i] = (ZxValue){.type = ZX_STRING, .heap = heaps + i};
  }
  ZxExport exports[] = {{.name = 0}, {.name = 1, .slot = 1}};
  ZxModule modules[] = {
      {.slots = 2, .exports = exports, .export_count = 2},
      {.id = 1, .init = 1, .slots = 1, .exports = exports, .export_count = 1}};
  ZxFunction functions[] = {{0}, {.module = 1}};
  ZxProgram p = {.functions = functions,
                 .function_count = 2,
                 .modules = modules,
                 .module_count = 2,
                 .strings = strings,
                 .string_count = 4};
  IrWords scratch = {0};
  ir_check_modules(&p, &scratch);
  assert(!scratch.size);
  modules[1].id = 2;
  invalid_modules(&p, &scratch);
  modules[1].id = 1;
  for (unsigned i = 2; i <= 4; i++) {
    exports[1].name = i;
    invalid_modules(&p, &scratch);
  }
  exports[1].name = 1;
  exports[1].slot = 2;
  invalid_modules(&p, &scratch);
  exports[1].slot = 1;
  modules[1].init = 0;
  invalid_modules(&p, &scratch);
  modules[1].init = 2;
  invalid_modules(&p, &scratch);
  modules[1].init = 1;
  p.entry = 2;
  invalid_modules(&p, &scratch);
  p.entry = -1;
  p.view = -1;
  ir_check_modules(&p, &scratch);
  free(scratch.words);
}

static void invalid_parent(const ZxProgram *p, const uint32_t *sig) {
  if (!setjmp(rejected)) {
    ir_check_parents(p, sig, (uint32_t[]){0});
    abort();
  }
}

static void parent_links(void) {
  uint32_t names[] = {0, 1}, sig[] = {1, ZX01_DYN, ZX01_DYN, 0};
  ZxImageParent parents[] = {
      {.kind = 1},
      {.kind = 128, .base = 1},
      {.kind = 130, .base = 128, .names = names, .name_count = 2}};
  ZxFunction f = {0};
  ZxProgram p = {.parents = parents,
                 .parent_count = 3,
                 .functions = &f,
                 .function_count = 1,
                 .string_count = 2};
  ir_check_parents(&p, sig, (uint32_t[]){0});
  parents[0].kind = 18;
  invalid_parent(&p, sig);
  parents[0].kind = 1;
  parents[2].kind = 128;
  invalid_parent(&p, sig);
  parents[2].kind = 130;
  parents[2].base = 129;
  invalid_parent(&p, sig);
  parents[2].base = 1;
  names[1] = 0;
  invalid_parent(&p, sig);
  names[1] = 2;
  invalid_parent(&p, sig);
  names[1] = 1;
  f.captures = 1;
  invalid_parent(&p, sig);
  f.captures = 0;
  for (unsigned i = 0; i < 4; i++) {
    sig[i] ^= 1;
    invalid_parent(&p, sig);
    sig[i] ^= 1;
  }
  ir_check_parents(&p, sig, (uint32_t[]){0});
}

static void linked_intrinsics(void) {
  IrWords body = {0};
  *ir_reserve(&body, 1) = 1;
  size_t block = ir_block(&body, 0);
  uint32_t unary[] = {ZX01_COMPAT_UNARY, 3, 3, 3};
  uint32_t binary[] = {ZX01_COMPAT_ARITH, 4, 4, 4, 4};
  ir_emit(&body, block, ZX01_INTRINSIC, ZX01_DYN, unary, 3);
  size_t first = body.size;
  ir_emit(&body, block, ZX01_INTRINSIC, ZX01_DYN, unary, 4);
  size_t second = body.size;
  ir_emit(&body, block, ZX01_INTRINSIC, ZX01_DYN, binary, 5);
  unsigned char keep[5] = {1};
  uint32_t queue[5] = {0}, count = 1;
  uint32_t host = 4;
  ir_emit(&body, block, ZX01_HOST_BIND, ZX01_FN, &host, 1);
  IrFunction direct[5] = {0};
  direct[3].body = body;
  ZxFunction f[5] = {0};
  f[4].module = 1;
  ZxModule modules[] = {{.slots = 2}, {.init = 2}};
  ZxProgram p = {
      .functions = f, .function_count = 5, .modules = modules, .module_count = 2};
  IrWords functions = {0};
  IrLinkEffects effects = {0};
  ir_trace_body(direct, 3, &p, keep, queue, &count, &functions, &effects);
  assert(effects.bindings.size == 2 && effects.bindings.words[0] == 1 &&
         effects.bindings.words[1] == UINT32_MAX);
  free(effects.bindings.words);
  IrWords hosts = effects.hosts;
  assert(functions.size == 4 && hosts.size == 2 && hosts.words[0] == 3);
  assert(count == 3 && queue[1] == 3 && queue[2] == 4);
  uint32_t map[] = {0, UINT32_MAX, UINT32_MAX, 1, 2};
  ir_remap_sites(direct, &functions, &hosts, map);
  assert(hosts.words[0] == 1 && hosts.words[1] == body.size - 1);
  assert(body.words[hosts.words[1]] == host);
  free(functions.words);
  free(hosts.words);
  assert(body.words[first - 1] == 3);
  assert(body.words[first + 2] == 3 && body.words[first + 3] == 3 &&
         body.words[first + 4] == 1);
  assert(body.words[second + 2] == 4 && body.words[second + 3] == 4 &&
         body.words[second + 4] == 4 && body.words[second + 5] == 2);
  free(body.words);
}

static void debug_records(void) {
  ZxModule module = {0};
  ZxProgram program = {.module_count = 1, .modules = &module, .string_count = 1};
  uint32_t sig[] = {0, ZX01_VOID, 0}, offset = 0, args[] = {0, 1, 0, 0}, def = 1;
  IrDeclarations decl = {&program, sig, &offset, 1, 0, 0, 0};
  IrOp ops[] = {{.op = ZX01_DEBUG_INFO, .n = 2, .a = args},
                {.op = ZX01_NEW, .type = ZX01_CELL},
                {.op = ZX01_DEBUG_SCOPE, .n = 4, .a = args},
                {.op = ZX01_RETURN}};
  IrBlock block = {.count = 4};
  IrIndex index = {&block, ops, &def, NULL, 1, 1};
  ir_check_function(&index, &decl);
  args[2] = 1;
  invalid_reference(&index, &decl, NULL);
  args[2] = 0;
  ops[2].n = 3;
  invalid_reference(&index, &decl, NULL);
  ops[2].n = 4;
  ops[0].op = ZX01_LINE;
  ops[0].n = 1;
  invalid_reference(&index, &decl, NULL);
}

static void reject_rewrite(IrWords *body, IrWords *lines, IrWords *control,
                           IrWords *scratch) {
  if (!setjmp(rejected)) {
    ir_graph_pass(body, lines, control, scratch, 1, NULL, 1);
    abort();
  }
}

static void reserved_ids(void) {
  IrWords body = {0}, lines = {0}, scratch = {0}, control = {0};
  *ir_reserve(&body, 1) = 1;
  size_t entry = ir_block(&body, 1);
  body.words[entry - 1] = ZX01_I32;
  ir_emit(&body, entry, ZX01_RETURN, ZX01_VOID, (uint32_t[]){0}, 1);
  *ir_reserve(&lines, 1) = 0;
  ir_graph_pass(&body, &lines, &control, &scratch, 1, NULL, 1);
  body.words[entry - 1] = ZX01_VOID;
  reject_rewrite(&body, &lines, &control, &scratch);
  body.words[entry - 1] = 3;
  reject_rewrite(&body, &lines, &control, &scratch);
  body.size = 0;
  *ir_reserve(&body, 1) = 1;
  entry = ir_block(&body, 0);
  ir_emit(&body, entry, 3, ZX01_I32, NULL, 0);
  ir_emit(&body, entry, ZX01_RETURN, ZX01_VOID, (uint32_t[]){0}, 1);
  *ir_reserve(&lines, 1) = 0;
  reject_rewrite(&body, &lines, &control, &scratch);
  body.words[entry + 1] = ir_header(ZX01_UNDEFINED, 3, 0);
  reject_rewrite(&body, &lines, &control, &scratch);
  free(body.words);
  free(lines.words);
  free(scratch.words);
  free(control.words);
}

static void rewritten(void) {
  IrWords body = {0}, lines = {0}, scratch = {0}, control = {0};
  *ir_reserve(&body, 1) = 1;
  size_t entry = ir_block(&body, 0);
  ir_emit(&body, entry, ZX01_CONST, ZX01_I32, (uint32_t[]){12}, 1);
  ir_emit(&body, entry, ZX01_CONST, ZX01_I32, (uint32_t[]){42}, 1);
  ir_emit(&body, entry, ZX01_RETURN, ZX01_VOID, (uint32_t[]){1}, 1);
  ir_optimize(&body, &lines, &control, &scratch, 2, NULL);
  assert(lines.size == 2 && body.words[body.size - 1] == 0);
  /* Stale pre-compaction ID, then an incorrect line map. */
  body.words[body.size - 1] = 1;
  reject_rewrite(&body, &lines, &control, &scratch);
  body.words[body.size - 1] = 0;
  lines.size--;
  reject_rewrite(&body, &lines, &control, &scratch);
  free(body.words);
  free(lines.words);
  free(scratch.words);
  free(control.words);
}

static void alias_storage(void) {
  if (setjmp(rejected)) {
    abort();
  }
  IrWords body = {0}, types = {0}, lines = {0}, scratch = {0}, control = {0};
  uint32_t pair[] = {ZX01_I32, ZX01_I32};
  IrSignature blocks[] = {{0}, {pair, 2}, {pair, 2}};
  IrBuilder b = ir_begin(&body, &types, ZX01_I32, blocks, 3);
  ir_position(&b, 0);
  ir_constant(&b, ZX01_I32, 42);
  ir_constant(&b, ZX01_I32, 41);
  ir_transfer(&b, UINT32_MAX, (IrEdge){1, 2, (uint32_t[]){0, 1}}, (IrEdge){0});
  ir_position(&b, 1);
  ir_transfer(&b, UINT32_MAX, (IrEdge){2, 2, (uint32_t[]){3, 2}}, (IrEdge){0});
  ir_position(&b, 2);
  uint32_t result = ir_append(&b, ZX01_SUB, ZX01_I32, (uint32_t[]){5, 4}, 2);
  ir_return(&b, result);
  uint32_t values = ir_finish(&b);
  /* Four pending parameter aliases share two chains. Both must resolve
   * before folding and before the live queue becomes the value map. */
  uint32_t kept = ir_graph_pass(&body, &lines, &control, &scratch, values, NULL, 0);
  assert(kept == 1 && body.words[0] == 1 && lines.size == 2);
  assert(body.words[3] == ir_header(ZX01_CONST, ZX01_I32, 1) && body.words[4] == 1);
  ir_graph_pass(&body, &lines, &control, &scratch, kept, NULL, 1);
  assert(scratch.size == 2 * kept);
  free(types.words);
  free(body.words);
  free(lines.words);
  free(control.words);
  free(scratch.words);
}

static void index_storage(void) {
  if (setjmp(rejected)) {
    abort();
  }
  IrWords body = {0}, lines = {0}, scratch = {0}, control = {0};
  *ir_reserve(&body, 1) = 2;
  size_t entry = ir_block(&body, 0);
  ir_emit(&body, entry, ZX01_DEBUG_INFO, ZX01_VOID, (uint32_t[]){0, 1}, 2);
  ir_emit(&body, entry, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
  ir_emit(&body, entry, ZX01_NEW, ZX01_CELL, (uint32_t[]){0}, 1);
  uint32_t n = UINT16_MAX + 1u;
  uint32_t *args = ir_operands(&body, entry, ZX01_DEBUG_SCOPE, ZX01_VOID, n);
  memset(args, 0, n * sizeof *args);
  for (uint32_t i = 3; i < n; i += 2) {
    args[i] = 1;
  }
  ir_emit(&body, entry, ZX01_JUMP, ZX01_VOID, (uint32_t[]){1, 0}, 2);
  size_t second = ir_block(&body, 0);
  ir_emit(&body, second, ZX01_RETURN, ZX01_VOID, NULL, 0);
  ir_optimize(&body, &lines, &control, &scratch, 2, NULL);
  assert(lines.size == 6 && control.capacity < n);
  /* Grow across a block boundary. Earlier definition and edge records
   * must still address the same SSA value after the allocation moves. */
  body.size = 0;
  *ir_reserve(&body, 1) = 2;
  entry = ir_block(&body, 0);
  ir_emit(&body, entry, ZX01_CONST, ZX01_I32, (uint32_t[]){42}, 1);
  ir_emit(&body, entry, ZX01_JUMP, ZX01_VOID, (uint32_t[]){1, 0}, 2);
  second = ir_block(&body, 0);
  for (unsigned i = 0; i < 1024; i++) {
    ir_emit(&body, second, ZX01_CONST, ZX01_I32, (uint32_t[]){i}, 1);
  }
  ir_emit(&body, second, ZX01_RETURN, ZX01_VOID, (uint32_t[]){0}, 1);
  lines.size = 0;
  ir_optimize(&body, &lines, &control, &scratch, 1025, NULL);
  assert(lines.size == 2 && body.words[body.size - 1] == 0);
  free(body.words);
  free(lines.words);
  free(scratch.words);
  free(control.words);
}

static void transfer_sizes(void) {
  IrWords body = {0};
  for (uint32_t n = UINT16_MAX - 1u; n <= UINT16_MAX + 1u; n++) {
    body.size = 0;
    *ir_reserve(&body, 1) = 3;
    size_t first = ir_block(&body, 0);
    IrEdgeSlots edges = ir_transfer_slots(&body, first, ZX01_BRANCH, 9, 1, n - 6, 2, 1);
    for (uint32_t i = 0; i < n - 6; i++) {
      edges.yes[i] = i;
    }
    edges.no[0] = 42;
    IrCursor cursor = {body.words + first + 1, body.words + body.size};
    uint32_t op, type, count;
    const uint32_t *a = ir_read_op(&cursor, &op, &type, &count);
    assert(cursor.at == cursor.end && op == ZX01_BRANCH && !type && count == n);
    assert(a[0] == 9 && a[1] == 1 && a[2] == n - 6 && a[n - 4] == n - 7);
    assert(a[n - 3] == 2 && a[n - 2] == 1 && a[n - 1] == 42);
  }
  free(body.words);
}

int main(void) {
  reserved_ids();
  rewritten();
  references();
  globals();
  debug_records();
  module_names();
  parent_links();
  linked_intrinsics();
  dynamic_values();
  scalars();
  memory();
  vector();
  edges();
  transfer_sizes();
  index_storage();
  alias_storage();
  inferred_blocks();
  builder();
  IrWords body = {0};
  *ir_reserve(&body, 1) = 2;
  size_t first = ir_block(&body, 1);
  body.words[first - 1] = 3;
  uint32_t *args = calloc(UINT16_MAX + 1u, sizeof *args);
  assert(args);
  for (uint32_t n = UINT16_MAX - 1u; n <= UINT16_MAX + 1u; n++) {
    args[n - 1] = n;
    ir_emit(&body, first, 9, 3, args, n);
  }
  free(args);
  size_t second = ir_block(&body, 0);
  ir_emit(&body, second, 1, 0, NULL, 0);
  IrCursor cursor = {body.words + 1, body.words + body.size};
  uint32_t params, count, op, type, n;
  const uint32_t *types = ir_read_block(&cursor, &params, &count);
  assert(params == 1 && types[0] == 3 && count == 3);
  for (uint32_t i = 0; i < count; i++) {
    const uint32_t *start = cursor.at;
    const uint32_t *values = ir_read_op(&cursor, &op, &type, &n);
    assert(op == 9 && type == 3 && n == UINT16_MAX - 1u + i && values[n - 1] == n);
    truncated(start, (size_t)(cursor.at - start) - 1, 0);
    if (i) {
      truncated(start, 1, 0);
    }
  }
  ir_read_block(&cursor, &params, &count);
  assert(!params && count == 1);
  ir_read_op(&cursor, &op, &type, &n);
  assert(op == 1 && !type && !n && cursor.at == cursor.end);
  truncated(body.words + 1, 2, 1);
  truncated(body.words + 1, 3, 1);
  free(body.words);
  return 0;
}
