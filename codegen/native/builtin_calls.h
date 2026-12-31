#ifndef ZIRAN_NATIVE_BUILTIN_CALLS_H
#define ZIRAN_NATIVE_BUILTIN_CALLS_H

/* Calls of Number, String and String.fromCharCode, whose usual answer needs no call:
 * a number or text is itself, and the runner keeps the texts of the ASCII letters. */

/* The call that alone reads the builtin that the operation at PC loads, or 0. */
static uint32_t builtin_reader(const Emitter *e, const unsigned char *label,
                               uint32_t pc) {
  enum { NEAR = 32 };

  const ZxFunction *f = e->f;
  const ZxInstruction *op = f->code + pc;
  if (op->op != ZX_OP_BUILTIN ||
      (op->args[1] != ZX_BUILTIN_NUMBER && op->args[1] != ZX_BUILTIN_STRING &&
       op->args[1] != ZX_BUILTIN_FROM_CHAR_CODE)) {
    return 0;
  }
  uint32_t reg = op->args[0];
  for (uint32_t at = pc + 1; at < f->length && at - pc < NEAR && !label[at]; at++) {
    const ZxInstruction *next = f->code + at;
    if (next->op == ZX_OP_CALL && next->args[1] == reg) {
      return next->count == 3 && next->args[2] != reg &&
                     (next->args[0] == reg || register_dead_after(f, at + 1, reg))
                 ? at
                 : 0;
    }
    if (e->reader && e->reader[at]) {
      return 0;
    }
    for (uint32_t k = 0; k < next->count; k++) {
      if (next->args[k] == reg && copy_operand(next, k)) {
        return 0;
      }
    }
  }
  return 0;
}

/* The CALL at PC of the builtin that LOAD would have loaded. */
static void builtin_call(Emitter *e, const ZxInstruction *load,
                         const ZxInstruction *call, uint32_t pc) {
  FILE *out = e->out;
  uint32_t dst = call->args[0], src = call->args[2];
  int number = load->args[1] == ZX_BUILTIN_NUMBER;
  uint32_t itself = number                               ? ZX_NUMBER
                    : load->args[1] == ZX_BUILTIN_STRING ? ZX_STRING
                                                         : 0;
  RegFact input = get_fact(e, src);
  clear_fact(e, load->args[0]);
  if (number && input.known && input.tag == ZX_NUMBER) {
    copy_register(e, pc, dst, src);
    e->facts[dst] = input;
    return;
  }
  e->uses_dense_slot = 1;
  address(e, pc, "a", src);
  address(e, pc, "d", dst);
  if (itself) {
    fprintf(out, "  %%hit%u = call i1 @zx_value_itself(ptr %%a%u, ptr %%d%u, i32 %u)\n",
            pc, pc, pc, itself);
  } else {
    fprintf(out,
            "  %%hit%u = call i1 @zx_text_of_code(ptr %%ctx, ptr %%a%u, ptr %%d%u)\n",
            pc, pc, pc);
  }
  fprintf(out, "  br i1 %%hit%u, label %%join%u, label %%dyn%u\ndyn%u:\n", pc, pc, pc,
          pc);
  if (itself) {
    /* The plain digits of a text, or the text of a number. */
    fprintf(out,
            "  %%made%u = call i32 @%sptr %%a%u, ptr %%d%u)\n"
            "  %%whole%u = icmp ne i32 %%made%u, 0\n"
            "  br i1 %%whole%u, label %%join%u, label %%other%u\nother%u:\n",
            pc, number ? "zx_ir_digits(" : "zx_ir_number_text(ptr %ctx, ", pc, pc, pc,
            pc, pc, pc, pc, pc);
  }
  if (e->line) {
    emit_line_call(e);
  }
  slow_operation(e, load);
  slow_operation(e, call);
  fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  if (number) {
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER};
  } else {
    clear_fact(e, dst);
  }
}

static void builtin_helpers(FILE *out) {
  fprintf(out,
          "define internal i1 @zx_value_itself(ptr %%a, ptr %%d, i32 %%kind) "
          "alwaysinline {\n"
          "  %%tag = load i32, ptr %%a\n"
          "  %%same = icmp eq i32 %%tag, %%kind\n"
          "  br i1 %%same, label %%kinds, label %%miss\n"
          "kinds:\n"
          "  %%number = icmp eq i32 %%kind, %u\n"
          "  br i1 %%number, label %%hit, label %%text\n"
          "text:\n" /* Byte strings and symbols are marked. */
          "  %%p = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%p\n"
          "  %%mark = getelementptr %%Heap, ptr %%heap, i32 0, i32 2\n"
          "  %%marked = load i16, ptr %%mark\n"
          "  %%plain = icmp eq i16 %%marked, 0\n"
          "  br i1 %%plain, label %%hit, label %%miss\n"
          "hit:\n"
          "  call void @zx_value_copy(ptr %%d, ptr %%a)\n"
          "  ret i1 true\n"
          "miss:\n  ret i1 false\n}\n"
          "define internal i1 @zx_text_of_code(ptr %%ctx, ptr %%a, ptr %%d) "
          "alwaysinline {\n"
          "  %%tag = load i32, ptr %%a\n"
          "  %%number = icmp eq i32 %%tag, %u\n"
          "  br i1 %%number, label %%code, label %%miss\n"
          "code:\n"
          "  %%p = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%x = load double, ptr %%p\n"
          "  %%low = fcmp oge double %%x, 0.0\n"
          "  %%high = fcmp olt double %%x, 128.0\n"
          "  %%ascii = and i1 %%low, %%high\n"
          "  br i1 %%ascii, label %%letter, label %%miss\n"
          "letter:\n"
          "  %%unit = fptoui double %%x to i32\n"
          "  %%hit = call i1 @zx_text_of_unit(ptr %%ctx, i32 %%unit, ptr %%d)\n"
          "  ret i1 %%hit\n"
          "miss:\n  ret i1 false\n}\n",
          ZX_NUMBER, ZX_NUMBER);
}

/* Baseline ARMv7 has no integer divide. Keep constant divisors visible to
 * LLVM and form a variable quotient one bit at a time on 32-bit targets.
 * The caller traps zero. Unsigned magnitudes preserve INT_MIN / -1. */
static void word_division_helper(FILE *out) {
  fputs("declare i32 @llvm.ctlz.i32(i32, i1 immarg)\n"
        "declare i32 @llvm.abs.i32(i32, i1 immarg)\n"
        "define internal i32 @zx_div32(i32 %x, i32 %y, i1 %signed) alwaysinline "
        "nounwind {\n"
        "  %wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) to "
        "i64), 8\n"
        "  %constant = call i1 @llvm.is.constant.i32(i32 %y)\n"
        "  %direct = or i1 %wide, %constant\n"
        "  br i1 %direct, label %native, label %magnitudes\n"
        "native:\n"
        "  %minus = icmp eq i32 %y, -1\n"
        "  %safe = select i1 %minus, i32 1, i32 %y\n"
        "  %neg = sub i32 0, %x\n"
        "  %q = sdiv i32 %x, %safe\n"
        "  %s = select i1 %minus, i32 %neg, i32 %q\n"
        "  %u = udiv i32 %x, %y\n"
        "  %result = select i1 %signed, i32 %s, i32 %u\n"
        "  ret i32 %result\n"
        "magnitudes:\n"
        "  %ax = call i32 @llvm.abs.i32(i32 %x, i1 false)\n"
        "  %ay = call i32 @llvm.abs.i32(i32 %y, i1 false)\n"
        "  %a = select i1 %signed, i32 %ax, i32 %x\n"
        "  %b = select i1 %signed, i32 %ay, i32 %y\n"
        "  %less = icmp ult i32 %a, %b\n"
        "  br i1 %less, label %zero, label %align\n"
        "zero:\n"
        "  ret i32 0\n"
        "align:\n"
        "  %az = call i32 @llvm.ctlz.i32(i32 %a, i1 true)\n"
        "  %bz = call i32 @llvm.ctlz.i32(i32 %b, i1 true)\n"
        "  %shift = sub i32 %bz, %az\n"
        "  %top = shl i32 %b, %shift\n"
        "  br label %divide\n"
        "divide:\n"
        "  %step = phi i32 [%top, %align], [%half, %divide]\n"
        "  %rem = phi i32 [%a, %align], [%rest, %divide]\n"
        "  %prefix = phi i32 [0, %align], [%quotient, %divide]\n"
        "  %take = icmp uge i32 %rem, %step\n"
        "  %sub = select i1 %take, i32 %step, i32 0\n"
        "  %rest = sub i32 %rem, %sub\n"
        "  %half = lshr i32 %step, 1\n"
        "  %next = shl i32 %prefix, 1\n"
        "  %bit = zext i1 %take to i32\n"
        "  %quotient = or i32 %next, %bit\n"
        "  %done = icmp eq i32 %step, %b\n"
        "  br i1 %done, label %exit, label %divide\n"
        "exit:\n"
        "  %signs = xor i32 %x, %y\n"
        "  %different = icmp slt i32 %signs, 0\n"
        "  %negative = and i1 %signed, %different\n"
        "  %opposite = sub i32 0, %quotient\n"
        "  %answer = select i1 %negative, i32 %opposite, i32 %quotient\n"
        "  ret i32 %answer\n"
        "}\n",
        out);
}

/* ARMv7 and baseline x86-64 have no integral rounding instruction. Remove
 * fractional bits directly so standalone assembly doesn't need libm. For
 * |x| < 1 retain only the sign. At 2^52 and above every finite value is
 * integral, and infinities and NaNs also pass through unchanged. */
static void rounding_helpers(FILE *out, int standalone) {
  static const char *const ops[] = {"trunc", "floor", "ceil"};
  if (standalone) {
    fputs("define internal double @zx_integral(double %x, i32 %mode) alwaysinline "
          "nounwind {\n"
          "  %bits = bitcast double %x to i64\n"
          "  %mag = and i64 %bits, 9223372036854775807\n"
          "  %exp = lshr i64 %mag, 52\n"
          "  %whole = icmp uge i64 %exp, 1075\n"
          "  br i1 %whole, label %same, label %cut\n"
          "same:\n  ret double %x\n"
          "cut:\n"
          "  %tiny = icmp ult i64 %exp, 1023\n"
          "  %fraction = sub i64 1075, %exp\n"
          "  %shift = select i1 %tiny, i64 63, i64 %fraction\n"
          "  %mask = shl i64 -1, %shift\n"
          "  %integer = and i64 %bits, %mask\n"
          "  %value = bitcast i64 %integer to double\n"
          "  %changed = icmp ne i64 %integer, %bits\n"
          "  %negative = icmp slt i64 %bits, 0\n"
          "  %direction = select i1 %negative, i32 1, i32 2\n"
          "  %away = icmp eq i32 %direction, %mode\n"
          "  %adjust = and i1 %changed, %away\n"
          "  %unit = select i1 %negative, double -1.0, double 1.0\n"
          "  %next = fadd double %value, %unit\n"
          "  %result = select i1 %adjust, double %next, double %value\n"
          "  ret double %result\n}\n",
          out);
  }
  for (unsigned i = 0; i < 3; ++i) {
    const char *op = ops[i];
    fprintf(out,
            "define internal double @zx_%s.f64(double %%x) alwaysinline nounwind {\n",
            op);
    if (standalone) {
      fprintf(out, "  %%r = call double @zx_integral(double %%x, i32 %u)\n", i);
    } else {
      fprintf(out, "  %%r = call double @llvm.%s.f64(double %%x)\n", op);
    }
    fputs("  ret double %r\n}\n", out);
    fprintf(out,
            "define internal float @zx_%s.f32(float %%x) alwaysinline nounwind {\n",
            op);
    if (standalone) {
      fprintf(out,
              "  %%d = fpext float %%x to double\n"
              "  %%v = call double @zx_integral(double %%d, i32 %u)\n"
              "  %%r = fptrunc double %%v to float\n",
              i);
    } else {
      fprintf(out, "  %%r = call float @llvm.%s.f32(float %%x)\n", op);
    }
    fputs("  ret float %r\n}\n", out);
  }
}

/* The caller checks the divisor before entry. On 32-bit targets align its
 * top bit with the dividend, then subtract at most once per bit.
 * Quotients need every bit, remainders can stop as soon as rest < b.
 * Unsigned magnitudes include |INT64_MIN|. Retain native division on 64-bit targets.
 */
static void wide_division_helpers(FILE *out) {
  fputs("declare i64 @llvm.ctlz.i64(i64, i1 immarg)\n"
        "define internal i64 @zx_udivrem64(i64 %a, i64 %b, i1 %divide) alwaysinline "
        "nounwind {\n"
        "entry:\n"
        "  %wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) to "
        "i64), 8\n"
        "  br i1 %wide, label %native, label %check\n"
        "native:\n"
        "  %div = udiv i64 %a, %b\n"
        "  %mod = urem i64 %a, %b\n"
        "  %direct = select i1 %divide, i64 %div, i64 %mod\n"
        "  ret i64 %direct\n"
        "check:\n"
        "  %less = icmp ult i64 %a, %b\n"
        "  br i1 %less, label %same, label %align\n"
        "same:\n"
        "  %small = select i1 %divide, i64 0, i64 %a\n"
        "  ret i64 %small\n"
        "align:\n"
        "  %az = call i64 @llvm.ctlz.i64(i64 %a, i1 true)\n"
        "  %bz = call i64 @llvm.ctlz.i64(i64 %b, i1 true)\n"
        "  %shift = sub i64 %bz, %az\n"
        "  %top = shl i64 %b, %shift\n"
        "  br label %reduce\n"
        "reduce:\n"
        "  %step = phi i64 [%top, %align], [%half, %reduce]\n"
        "  %rem = phi i64 [%a, %align], [%rest, %reduce]\n"
        "  %prefix = phi i64 [0, %align], [%quotient, %reduce]\n"
        "  %take = icmp uge i64 %rem, %step\n"
        "  %next = shl i64 %prefix, 1\n"
        "  %bit = zext i1 %take to i64\n"
        "  %quotient = or i64 %next, %bit\n"
        "  %sub = select i1 %take, i64 %step, i64 0\n"
        "  %rest = sub i64 %rem, %sub\n"
        "  %half = lshr i64 %step, 1\n"
        "  %last = icmp eq i64 %step, %b\n"
        "  %smallrest = icmp ult i64 %rest, %b\n"
        "  %done = select i1 %divide, i1 %last, i1 %smallrest\n"
        "  br i1 %done, label %exit, label %reduce\n"
        "exit:\n"
        "  %answer = select i1 %divide, i64 %quotient, i64 %rest\n"
        "  ret i64 %answer\n"
        "}\n"
        "define internal i64 @zx_sdivrem64(i64 %x, i64 %y, i1 %divide) alwaysinline "
        "nounwind {\n"
        "  %wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) to "
        "i64), 8\n"
        "  br i1 %wide, label %native, label %magnitudes\n"
        "native:\n"
        "  %minusone = icmp eq i64 %y, -1\n"
        "  %safe = select i1 %minusone, i64 1, i64 %y\n"
        "  %div = sdiv i64 %x, %safe\n"
        "  %neg = sub i64 0, %x\n"
        "  %q = select i1 %minusone, i64 %neg, i64 %div\n"
        "  %mod = srem i64 %x, %safe\n"
        "  %direct = select i1 %divide, i64 %q, i64 %mod\n"
        "  ret i64 %direct\n"
        "magnitudes:\n"
        "  %negative = icmp slt i64 %x, 0\n"
        "  %minus = icmp slt i64 %y, 0\n"
        "  %nx = sub i64 0, %x\n"
        "  %ny = sub i64 0, %y\n"
        "  %a = select i1 %negative, i64 %nx, i64 %x\n"
        "  %b = select i1 %minus, i64 %ny, i64 %y\n"
        "  %r = call i64 @zx_udivrem64(i64 %a, i64 %b, i1 %divide)\n"
        "  %flip = and i1 %divide, %minus\n"
        "  %sign = xor i1 %negative, %flip\n"
        "  %nr = sub i64 0, %r\n"
        "  %result = select i1 %sign, i64 %nr, i64 %r\n"
        "  ret i64 %result\n"
        "}\n"
        "define internal i64 @zx_srem64(i64 %x, i64 %y) alwaysinline nounwind {\n"
        "  %r = call i64 @zx_sdivrem64(i64 %x, i64 %y, i1 false)\n"
        "  ret i64 %r\n"
        "}\n",
        out);
}

/* Both halves convert exactly. Only the final sum rounds to binary64. */
static void wide_number_helpers(FILE *out) {
  for (int sign = 0; sign <= 1; ++sign) {
    fprintf(
        out,
        "define internal double @zx_%swide_number(i64 %%x) alwaysinline nounwind {\n"
        "  %%wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) to "
        "i64), 8\n"
        "  br i1 %%wide, label %%native, label %%split\n"
        "native:\n"
        "  %%direct = %citofp i64 %%x to double\n"
        "  ret double %%direct\n"
        "split:\n"
        "  %%head = lshr i64 %%x, 32\n"
        "  %%hi = trunc i64 %%head to i32\n"
        "  %%lo = trunc i64 %%x to i32\n"
        "  %%upper = %citofp i32 %%hi to double\n"
        "  %%unsigned = uitofp i32 %%lo to double\n"
        "  %%scaled = fmul double %%upper, 4294967296.0\n"
        "  %%result = fadd double %%scaled, %%unsigned\n"
        "  ret double %%result\n"
        "}\n",
        sign ? "" : "u", sign ? 's' : 'u', sign ? 's' : 'u');
    /* A binary64 intermediate can round an integer just off a binary32
     * midpoint onto that midpoint. Above 2^53 keep the top 53 bits and
     * jam discarded bits into bit 11. The intermediate is then exact and
     * stays on the original side of every binary32 rounding boundary. */
    fprintf(out,
            "define internal float @zx_%swide_float(i64 %%x) alwaysinline nounwind {\n"
            "  %%wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) "
            "to i64), 8\n"
            "  br i1 %%wide, label %%native, label %%split\n"
            "native:\n"
            "  %%direct = %citofp i64 %%x to float\n"
            "  ret float %%direct\n"
            "split:\n"
            "  %%biased = add i64 %%x, %s\n"
            "  %%large = icmp uge i64 %%biased, %s\n"
            "  %%low = and i64 %%x, 2047\n"
            "  %%lost = icmp ne i64 %%low, 0\n"
            "  %%adjust = and i1 %%large, %%lost\n"
            "  %%top = and i64 %%x, -2048\n"
            "  %%odd = or i64 %%top, 2048\n"
            "  %%exact = select i1 %%adjust, i64 %%odd, i64 %%x\n"
            "  %%number = call double @zx_%swide_number(i64 %%exact)\n"
            "  %%result = fptrunc double %%number to float\n"
            "  ret float %%result\n"
            "}\n",
            sign ? "" : "u", sign ? 's' : 'u', sign ? "9007199254740992" : "0",
            sign ? "18014398509481984" : "9007199254740992", sign ? "" : "u");
  }
  /* The caller has checked the truncated value fits. Split the magnitude at
   * exactly 2^32, truncate the low part, then restore the sign modulo 2^64. */
  fputs("define internal i64 @zx_number_wide(double %x, i1 %signed) alwaysinline "
        "nounwind {\n"
        "  %wide = icmp eq i64 ptrtoint (ptr getelementptr (ptr, ptr null, i32 1) to "
        "i64), 8\n"
        "  br i1 %wide, label %native, label %split\n"
        "native:\n"
        "  %s = fptosi double %x to i64\n"
        "  %u = fptoui double %x to i64\n"
        "  %direct = select i1 %signed, i64 %s, i64 %u\n"
        "  ret i64 %direct\n"
        "split:\n"
        "  %abs = call double @llvm.fabs.f64(double %x)\n"
        "  %scaled = fmul double %abs, 0x3DF0000000000000\n"
        "  %hi = fptoui double %scaled to i32\n"
        "  %upper = uitofp i32 %hi to double\n"
        "  %base = fmul double %upper, 4294967296.0\n"
        "  %rest = fsub double %abs, %base\n"
        "  %lo = fptoui double %rest to i32\n"
        "  %a = zext i32 %hi to i64\n"
        "  %b = zext i32 %lo to i64\n"
        "  %head = shl i64 %a, 32\n"
        "  %magnitude = or i64 %head, %b\n"
        "  %negative = fcmp olt double %x, 0.0\n"
        "  %neg = sub i64 0, %magnitude\n"
        "  %result = select i1 %negative, i64 %neg, i64 %magnitude\n"
        "  ret i64 %result\n"
        "}\n",
        out);
}

static void remainder_helper(FILE *out) {
  /* Lower zx_number_remainder without a libm call or ARM integer division.
   * Work on magnitudes, restoring the dividend sign even for exact multiples.
   * Apply the core's exact subtraction for y <= x < 2*y at each binary scale.
   * Scaling up only when x-y >= y prevents overflow. Halving retraces those
   * exact doublings, including for subnormal divisors. */
  fputs("declare double @llvm.copysign.f64(double, double)\n"
        "declare double @llvm.fabs.f64(double)\n"
        "define internal double @zx_remainder(double %x, double %y) nounwind {\n"
        "entry:\n"
        "  %a = call double @llvm.fabs.f64(double %x)\n"
        "  %b = call double @llvm.fabs.f64(double %y)\n"
        "  %finite = fcmp olt double %a, 0x7FF0000000000000\n"
        "  %nonzero = fcmp ogt double %b, 0.0\n"
        "  %valid = and i1 %finite, %nonzero\n"
        "  br i1 %valid, label %compare, label %invalid\n"
        "invalid:\n  ret double 0x7FF8000000000000\n"
        "compare:\n"
        "  %less = fcmp olt double %a, %b\n"
        "  br i1 %less, label %same, label %near\n"
        "same:\n  ret double %x\n"
        "near:\n"
        "  %diff = fsub double %a, %b\n"
        "  %once = fcmp olt double %diff, %b\n"
        "  br i1 %once, label %done, label %range\n"
        "range:\n"
        "  %xs = fcmp ole double %a, 4294967295.0\n"
        "  %ys = fcmp oge double %b, 1.0\n"
        "  %words = and i1 %xs, %ys\n"
        "  br i1 %words, label %whole, label %scale\n"
        "whole:\n"
        "  %xi = fptoui double %a to i32\n"
        "  %yi = fptoui double %b to i32\n"
        "  %xd = uitofp i32 %xi to double\n"
        "  %yd = uitofp i32 %yi to double\n"
        "  %xe = fcmp oeq double %xd, %a\n"
        "  %ye = fcmp oeq double %yd, %b\n"
        "  %exact = and i1 %xe, %ye\n"
        "  br i1 %exact, label %divide, label %scale\n"
        /* For 32-bit words the division error is below 1/b, the minimum
         * distance from a nonintegral quotient to the next integer. */
        "divide:\n"
        "  %ratio = fdiv double %a, %b\n"
        "  %q = fptoui double %ratio to i32\n"
        "  %product = mul i32 %q, %yi\n"
        "  %ri = sub i32 %xi, %product\n"
        "  %word = uitofp i32 %ri to double\n"
        "  br label %done\n"
        "scale:\n"
        "  %base = phi double [%b, %range], [%b, %whole], [%twice, %scale]\n"
        "  %twice = fadd double %base, %base\n"
        "  %left = fsub double %a, %twice\n"
        "  %more = fcmp oge double %left, %twice\n"
        "  br i1 %more, label %scale, label %reduce\n"
        "reduce:\n"
        "  %step = phi double [%twice, %scale], [%half, %next]\n"
        "  %rem = phi double [%a, %scale], [%rest, %next]\n"
        "  %take = fcmp oge double %rem, %step\n"
        "  %sub = fsub double %rem, %step\n"
        "  %rest = select i1 %take, double %sub, double %rem\n"
        "  %last = fcmp olt double %rest, %b\n"
        "  br i1 %last, label %done, label %next\n"
        "next:\n"
        "  %half = fmul double %step, 0.5\n"
        "  br label %reduce\n"
        "done:\n"
        "  %mag = phi double [%diff, %near], [%word, %divide], [%rest, %reduce]\n"
        "  %result = call double @llvm.copysign.f64(double %mag, double %x)\n"
        "  ret double %result\n}\n",
        out);
}

#endif
