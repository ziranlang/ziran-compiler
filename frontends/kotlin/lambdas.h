/* A parenthesized expression can also start a lambda body. Commit to the
 * parameter list only when the matching arrow is present. */
static int lambda_parameters(Parser look) {
  if (at(&look, "->")) {
    return 1;
  }
  do {
    if (take(&look, "(")) {
      do {
        if (!letter(*look.token)) {
          return 0;
        }
        next(&look);
      } while (take(&look, ","));
      if (!take(&look, ")")) {
        return 0;
      }
    } else {
      if (!letter(*look.token)) {
        return 0;
      }
      next(&look);
    }
  } while (take(&look, ","));
  return at(&look, "->");
}

/* Share block-value lowering with try and runCatching. Destructure only
 * requested components, in declaration order, once per invocation. */
static Text value_statements(Parser *);

static Text named_lambda(Parser *p, int render, Text label) {
  Text outer_label = p->lambda_label;
  p->lambda_label = label;
  need(p, "{");
  Name *saved = p->locals;
  Text params = "", binds = "";
  int receiver = p->layout_receiver;
  if (render > 1) {
    if (lambda_parameters(*p) && !take(p, "->")) {
      source_error(p->src, p->start, "layout content takes no explicit parameter");
    }
    params = "$layout:any";
    p->layout_receiver = render;
  } else if (!lambda_parameters(*p)) {
    params = "it?:any";
    bind_name(p, &p->locals, "it");
  } else if (!take(p, "->")) {
    do {
      Text arg;
      if (take(p, "(")) {
        arg = fmt(p, "$parts%u", p->serial++);
        int index = 0;
        do {
          Text part = name(p);
          index++;
          if (strcmp(part, "_")) {
            bind_name(p, &p->locals, part);
            binds = fmt(p, "%sconst %s=%s.component%d();", binds, part, arg, index);
          }
        } while (take(p, ","));
        need(p, ")");
      } else {
        arg = name(p);
        if (!strcmp(arg, "_")) {
          arg = fmt(p, "$ignored%u", p->serial++);
        } else {
          bind_name(p, &p->locals, arg);
        }
      }
      params = fmt(p, "%s%s%s:any", params, *params ? "," : "", arg);
    } while (take(p, ","));
    need(p, "->");
  }
  int rendering = p->rendering;
  p->rendering = render;
  Text body = value_statements(p);
  p->lambda_label = outer_label;
  p->rendering = rendering;
  p->layout_receiver = receiver;
  p->locals = saved;
  if (render) {
    return fmt(
        p,
        "($scope:any%s%s)=>{const "
        "$previous=$current;$current=$scope;try{%s%s}finally{$current=$previous;}}",
        *params ? "," : "", params, binds, body);
  }
  return fmt(p, "(%s)=>{%s%s}", params, binds, body);
}

static Text lambda_mode(Parser *p, int render) {
  return named_lambda(p, render, NULL);
}

static Text lambda(Parser *p) {
  return lambda_mode(p, 0);
}

static Text collection_lambda(Parser *p, Text x, Text method) {
  Text fn = lambda(p);
  if (!strcmp(method, "mapIndexed")) {
    return fmt(p, "(($xs:any,$fn:any)=>$xs.map(($v:any,$i:number)=>$fn($i,$v)))(%s,%s)",
               x, fn);
  }
  /* Kotlin sortedBy returns a new list, preserves ties and sorts null first. */
  return fmt(p,
             "(($xs:any,$fn:any)=>$xs.slice().sort(($a:any,$b:any)=>{"
             "const a=$fn($a);const b=$fn($b);"
             "return a===b?0:a===null?-1:b===null?1:a<b?-1:a>b?1:0;}))(%s,%s)",
             x, fn);
}
