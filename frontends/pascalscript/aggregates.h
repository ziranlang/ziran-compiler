static Value indexed(Parser *p, Value v) {
  while (take(p, "[")) {
    Value idx = expression(p, 1);
    check(p, &integer, idx.type);
    need(p, "]");
    if (v.type == &string) {
      v = value(&string, fmt(p, "%s[(%s)-1]", v.code, idx.code));
      continue;
    }
    if (!v.type->element) {
      fail(p, "expected array");
    }
    Text box =
        fmt(p, "%s[$index(%s,%d,%d)]", v.code, idx.code, v.type->low, v.type->count);
    v = (Value){v.type->element, fmt(p, "%s.v", box), v.box ? box : NULL};
  }
  return v;
}

static int bound(Parser *p) {
  int sign = take(p, "-") ? -1 : 1;
  PsToken *t = p->tok;
  if (t->kind != TOK_NUMBER || t->number > 1000000000 || t->number != (int)t->number) {
    fail(p, "expected integer array bound");
  }
  p->tok++;
  return sign * (int)t->number;
}

static Kind *aggregate_type(Parser *p) {
  if (take(p, "array")) {
    need(p, "[");
    int lo = bound(p);
    need(p, "..");
    int hi = bound(p);
    need(p, "]");
    need(p, "of");
    if (hi < lo || hi - lo >= 1000000) {
      fail(p, "invalid array bounds");
    }
    enter(p);
    Kind *e = type(p);
    p->depth--;
    if (e->element) {
      fail(p, "nested arrays unsupported");
    }
    Kind *t = source_alloc(p->src->arena, sizeof *t);
    *t = (Kind){"array", fmt(p, "{v:%s}[]", e->normalized), "[]", e, lo, hi - lo + 1};
    return t;
  }
  return NULL;
}
