/* Kotlin Float operands are rounded at each arithmetic step, including
 * intermediate values that later participate in a Double expression. */
static Text float_operation(Parser *p, Text x, Text op, Text y, Numeric left,
                            Numeric right) {
  if (left == INTEGER || left == WIDE_INTEGER) {
    x = fmt(p, "Math.fround(%s)", x);
  }
  if (right == INTEGER || right == WIDE_INTEGER) {
    y = fmt(p, "Math.fround(%s)", y);
  }
  if (op[1] == '=') {
    return fmt(p, "(%s=Math.fround(%s %c %s))", x, x, op[0], y);
  }
  return fmt(p, "Math.fround(%s %s %s)", x, op, y);
}
