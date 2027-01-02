/* Compile with -O2 and link with modules/asm/ziran_asm.c, modules/elf/ziran_elf.c and
 * -lm. This executable deliberately links no C frontend. */
#include "../codegen/asm_ir.h"
#include "../codegen/ir_optimize.h"
#include "../codegen/ir_pack.h"
#include <assert.h>
#include <stdio.h>

_Noreturn void zx_error(const char *message, ...) {
  fprintf(stderr, "%s\n", message);
  abort();
}

static void check(const char *source, int intel, int valid) {
  IrWords body = {0}, types = {0};
  char error[512] = {0};
  uint32_t count = 0;
  int ok = asm_ir_scalar(source, strlen(source), intel, &body, &types, &count, error,
                         sizeof error);
  if (ok != valid) {
    fprintf(stderr, "%s\n%s\n", source, error);
    abort();
  }
  if (!valid) {
    assert(!body.size && !types.size && !count && *error);
  } else {
    IrCursor c = {body.words + 1, body.words + body.size};
    uint32_t params, ops, op, type, n;
    ir_read_block(&c, &params, &ops);
    assert(body.words[0] == 1 && !params && count == 6 && ops == 7);
    uint32_t expected[][4] = {{ZX01_CONST, 1, 0},          {ZX01_CONST, 1, 32768},
                              {ZX01_CONST, 1, UINT32_MAX}, {ZX01_CONST, 1, 3},
                              {ZX01_ADD, 2, 2, 3},         {ZX01_SUB, 2, 4, 3},
                              {ZX01_RETURN, 1, 5}};
    for (uint32_t i = 0; i < ops; ++i) {
      const uint32_t *a = ir_read_op(&c, &op, &type, &n);
      assert(op == expected[i][0] && n == expected[i][1] &&
             !memcmp(a, expected[i] + 2, n * 4));
      assert(type == (i == count ? ZX01_VOID : ZX01_I32));
    }
    assert(c.at == c.end);
    IrWords lines = {0}, control = {0}, scratch = {0};
    ir_optimize(&body, &lines, &control, &scratch, count, NULL);
    c = (IrCursor){body.words + 1, body.words + body.size};
    ir_read_block(&c, &params, &ops);
    assert(!params && ops == 2);
    const uint32_t *a = ir_read_op(&c, &op, &type, &n);
    assert(op == ZX01_CONST && type == ZX01_I32 && n == 1 && a[0] == UINT32_MAX);
    a = ir_read_op(&c, &op, &type, &n);
    assert(op == ZX01_RETURN && !type && n == 1 && !a[0] && c.at == c.end);
    IrWords image = {0};
    ir_pack(&image, &body);
    assert(image.size == 4 && image.words[0] == 1);
    free(image.words);
    free(lines.words);
    free(control.words);
    free(scratch.words);
  }
  free(body.words);
  free(types.words);
}

int main(void) {
  check(".text\n.globl main\nmain: movl $-1,%eax\nmovl $3,%ecx\naddl %ecx,%eax\nsubl "
        "%ecx,%eax\nret\n",
        0, 1);
  check("global main\nmain: mov eax,-1\nmov ecx,3\nadd eax,ecx\nsub eax,ecx\nret\n", 1,
        1);
  check("global main\nmain: mov ax,4\nret\n", 1, 0);
  check("global main\nmain: mov eax,4\n", 1, 0);
  check("global main\nmain: ret\nadd eax,4\n", 1, 0);
  check("global main\nmain: jmp main\n", 1, 0);
  return 0;
}
