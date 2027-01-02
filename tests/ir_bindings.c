/* Link a register initializer and caller with a direct IR function that
 * replaces a private closure. A dead function forces ID relocation.
 * From the SDK root, build with cc -std=gnu11 -O2 -Isrc
 * src/compiler/tests/ir_bindings.c src/compiler/codegen/zx01.c
 * src/zx/context.c build/libzx.a -lm -o build/ir-bindings-check */
#include "../codegen/ir_builder.h"
#include "../codegen/encode.h"
#include "../../zx/ops01.h"
#include <assert.h>
#include <stdio.h>

static void check_binding(int prune, int replace, int owned) {
  ZxRuntime runtime = {0};
  ZxValue strings[] = {zx_utf8(&runtime, "bindings"), zx_utf8(&runtime, "main")};
  ZxExport exported = {.name = 1, .slot = 1, .descriptor = UINT32_MAX};
  ZxModule module = {.slots = 2, .export_count = 1, .exports = &exported};
  ZxInstruction init[] = {{ZX_OP_CLOSURE, 2, (uint32_t[]){0, 2}},
                          {ZX_OP_GLOBAL_SET, 3, (uint32_t[]){0, 0, 0}},
                          {ZX_OP_CLOSURE, 2, (uint32_t[]){1, 3}},
                          {ZX_OP_GLOBAL_SET, 3, (uint32_t[]){0, 1, 1}},
                          {ZX_OP_UNDEFINED, 1, (uint32_t[]){2}},
                          {ZX_OP_RETURN, 1, (uint32_t[]){2}}};
  ZxInstruction old[] = {{ZX_OP_NUMBER, 3, (uint32_t[]){0, 0, 0x3ff00000}},
                         {ZX_OP_RETURN, 1, (uint32_t[]){0}}};
  ZxInstruction replacement[] = {{ZX_OP_NUMBER, 3, (uint32_t[]){0, 0, 0x40450000}},
                                 {ZX_OP_RETURN, 1, (uint32_t[]){0}}};
  ZxInstruction caller[] = {{ZX_OP_DIRECT, 2, (uint32_t[]){0, 4}},
                            {ZX_OP_GLOBAL_GET, 3, (uint32_t[]){1, 0, 0}},
                            {ZX_OP_CALL, 2, (uint32_t[]){2, 1}},
                            {ZX_OP_RETURN, 1, (uint32_t[]){2}}};
  ZxFunction functions[] = {{.registers = 3, .length = 6, .code = init},
                            {.registers = 1, .length = 2, .code = old},
                            {.registers = 1, .length = 2, .code = old},
                            {.name = 1, .registers = 3, .length = 4, .code = caller},
                            {0},
                            {.registers = 1, .length = 2, .code = replacement},
                            {.arity = 1, .parameters = (unsigned char[]){255}}};
  ZxImageParent parent = {.kind = 128, .initializer = 6};
  ZxProgram program = {.string_count = 2,
                       .strings = strings,
                       .module_count = 1,
                       .modules = &module,
                       .parent_count = 1,
                       .parents = &parent,
                       .function_count = 7,
                       .functions = functions,
                       .entry = 1,
                       .view = -1};
  IrFunction direct[7] = {0};
  IrWords types = {0};
  IrSignature entry = {0};
  IrBuilder b = ir_begin(&direct[4].body, &types, ZX01_DYN, &entry, 1);
  ir_position(&b, 0);
  if (!prune) {
    ir_append(&b, ZX01_CALL, ZX01_DYN, (uint32_t[]){1}, 1);
  }
  uint32_t closure = ir_append(&b, ZX01_CLOSURE, ZX01_FN, (uint32_t[]){5}, 1);
  uint32_t value = ir_append(&b, ZX01_BOX, ZX01_DYN, &closure, 1);
  if (replace) {
    ir_append(&b, ZX01_GLOBAL_SET, ZX01_VOID, (uint32_t[]){0, 0, value}, 3);
  }
  ir_return(&b, value);
  direct[4].values = ir_finish(&b);
  IrSignature maker = {(uint32_t[]){ZX01_DYN}, 1};
  b = ir_begin(&direct[6].body, &types, ZX01_DYN, &maker, 1);
  uint32_t base = ir_position(&b, 0);
  ir_return(&b, base);
  direct[6].values = ir_finish(&b);
  if (prune) {
    /* Force a discarded direct allocation to move behind the live prefix. */
    functions[1] = (ZxFunction){0};
    b = ir_begin(&direct[1].body, &types, ZX01_DYN, &entry, 1);
    ir_position(&b, 0);
    uint32_t dead = ir_append(&b, ZX01_CLOSURE, ZX01_FN, (uint32_t[]){5}, 1);
    ir_return(&b, ir_append(&b, ZX01_BOX, ZX01_DYN, &dead, 1));
    direct[1].values = ir_finish(&b);
  }
  CompilerImage image = (owned ? zx_encode_owned_ir : zx_encode_ir)(&program, &runtime,
                                                                    zx_null(), direct);
  if (owned) {
    for (unsigned i = 0; i < 7; ++i) {
      assert(!direct[i].body.words && !direct[i].lines.words && !direct[i].values);
    }
  } else {
    assert(direct[prune ? 3 : 4].body.words);
  }
  ZxRuntime reader = {0};
  zx_load(&reader, image.data, image.length);
  assert(reader.program.function_count == (prune ? 6u : 7u));
  assert(reader.program.parent_count == 1);
  assert(reader.program.parents[0].initializer == (prune ? 5u : 6u));
  ZxValue result = zx_start(&reader);
  assert(result.type == ZX_NUMBER);
  assert(result.number == (replace ? 42 : 1));
  compiler_dispose(&reader);
  free(image.data);
  free(types.words);
  for (unsigned i = 0; i < 7; ++i) {
    free(direct[i].body.words);
    free(direct[i].lines.words);
  }
  compiler_dispose(&runtime);
}

int main(void) {
  for (int prune = 0; prune < 2; ++prune) {
    for (int owned = 0; owned < 2; ++owned) {
      check_binding(prune, 0, owned);
      check_binding(prune, 1, owned);
    }
  }
  puts("Private closure reads passed with and without rebinding and pruning");
  return 0;
}
