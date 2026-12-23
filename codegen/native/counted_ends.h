#ifndef ZIRAN_NATIVE_COUNTED_ENDS_H
#define ZIRAN_NATIVE_COUNTED_ENDS_H

/* LLVM up to 21 makes an endless loop of `for (double i = 0; i <= 2147483647; i++)`.
 * It counts in 32 bits instead and forgets the number after the last one, which they
 * can't hold. The same happens at the other end when a loop counts down.
 *
 * It only does that to a comparison with a constant that it can see, also one that it
 * finds by itself, as in `i <= size - 1`. Where this compiler doesn't know better, the
 * comparison gets its number through a fence, which is no instruction. */
static int end_wraps(double end) {
  return end == INT32_MAX || end == INT32_MIN;
}

/* Whether the comparison K of two numbers, each with its value or NULL, needs that. */
static int end_needs_fence(uint32_t k, const double *x, const double *y) {
  return k >= 8 && k <= 11 && !(x && !end_wraps(*x)) && !(y && !end_wraps(*y));
}

/* The number that the block of PC has put into REG before, if it is a plain one. */
static int end_literal(const ZxFunction *f, const unsigned char *label, uint32_t pc,
                       uint32_t reg, double *number) {
  while (!label[pc] && pc--) {
    const uint32_t *a = f->code[pc].args;
    uint32_t op = f->code[pc].op, at = op == ZX_OP_NUMBER ? 1 : 2;
    int does = op == ZX_OP_CLEAR ? -1 : copy_operand(f->code + pc, 0);
    if (does < 0) {
      return 0; /* It may write any register. */
    }
    if (!(does & OPERAND_WRITES) || a[0] != reg) {
      continue;
    }
    if (op == ZX_OP_MOVE) {
      reg = a[1];
    } else if (op == ZX_OP_NUMBER || (op == ZX_OP_TYPED_CONST && a[1] == ZX01_F64)) {
      uint64_t bits = (uint64_t)a[at] | ((uint64_t)a[at + 1] << 32);
      memcpy(number, &bits, sizeof bits);
      return 1;
    } else {
      return 0;
    }
  }
  return 0;
}
#endif
