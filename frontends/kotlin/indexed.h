/* Kotlin evaluates the size and initializer once, then calls the initializer
 * in index order. Only primitive arrays have a zero-initializing overload. */
static Text indexed_collection(Parser *p, Text name) {
  int primitive = !strcmp(name, "DoubleArray") || !strcmp(name, "ShortArray");
  Text generic = "";
  if (!primitive && take(p, "<")) {
    generic = fmt(p, "<%s>", type(p));
    need(p, ">");
  }
  need(p, "(");
  Text size = expr(p, 0);
  Text init;
  if (take(p, ",") && !at(p, ")")) {
    init = expr(p, 0);
    take(p, ",");
    need(p, ")");
  } else {
    need(p, ")");
    init = primitive && !at(p, "{") ? "($index:number)=>0" : named_lambda(p, 0, name);
  }
  p->list_init = 1;
  return fmt(p, "$listInit%s(%s,%s%s)", generic, size, init, primitive ? ",true" : "");
}
