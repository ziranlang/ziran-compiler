static Value builtin(Parser *p, Text n) {
  need(p, "(");
  Value a = expression(p, 1);
  need(p, ")");
  if (eq(n, "length") && (a.type == &string || a.type->element)) {
    return value(&integer, fmt(p, "(%s).length", a.code));
  }
  if (eq(n, "inttostr") && a.type == &integer) {
    return value(&string, fmt(p, "String(%s)", a.code));
  }
  if (eq(n, "abs") && numeric(a.type)) {
    return value(a.type, fmt(p, "Math.abs(%s)", a.code));
  }
  if (eq(n, "trunc") && numeric(a.type)) {
    return value(&integer, fmt(p, "Math.trunc(%s)", a.code));
  }
  if (eq(n, "ord") && a.type == &boolean) {
    return value(&integer, fmt(p, "(%s?1:0)", a.code));
  }
  if ((eq(n, "high") || eq(n, "low")) && a.type->element) {
    return value(&integer,
                 fmt(p, "%d", a.type->low + (eq(n, "high") ? a.type->count - 1 : 0)));
  }
  fail(p, fmt(p, "unknown function or invalid argument to %s", n));
}
