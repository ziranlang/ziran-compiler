/* Kotlin evaluates the size and initializer once, then calls the initializer
 * in index order. Only primitive arrays have a zero-initializing overload. */
static Text indexed_collection(Parser *p, Text name) {
  int primitive = !strcmp(name, "ByteArray") || !strcmp(name, "DoubleArray") ||
                  !strcmp(name, "ShortArray");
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
    if (p->in_suspend && at(p, "{")) {
      Text fn = named_lambda(p, SUSPEND_LAMBDA, name);
      return fmt(
          p,
          "(yield* (function*($n:number,$f:any):Generator<any,any,any>{if($n<0)throw "
          "{$exception:'%s'};const $out:any[]=[];for(let "
          "$i=0;$i<$n;++$i)$out.push(yield* $f($i));return $out;})(%s,%s))",
          primitive ? "NegativeArraySizeException" : "IllegalArgumentException", size,
          fn);
    }
    init = primitive && !at(p, "{") ? "($index:number)=>0" : named_lambda(p, 0, name);
  }
  p->list_init = 1;
  return fmt(p, "$listInit%s(%s,%s%s)", generic, size, init, primitive ? ",true" : "");
}
