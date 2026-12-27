/* Foundation owns the builder and its item receivers. Only item content
 * renders. Key and content-type selectors run outside composition. */
static int lazy_symbol(Parser *p, Text n, Text symbol) {
  Text path = lookup(p->type_imports, n);
  const char prefix[] = "androidx.compose.foundation.lazy.";
  if (path) {
    return !strncmp(path, prefix, sizeof prefix - 1) &&
           !strcmp(path + sizeof prefix - 1, symbol);
  }
  return p->lazy_star && !strcmp(n, symbol) && !has(p->results, n);
}

/* Preserve source evaluation order, including named arguments. */
static Text slot_args(Parser *p, const char *const *names, unsigned count, int single,
                      unsigned slots, int layout, unsigned required) {
  Text result = "";
  if (!take(p, "(")) {
    if (required) {
      source_error(p->src, p->start, "missing required dialog arguments");
    }
    if (layout && !at(p, "{")) {
      source_error(p->src, p->start, "missing layout content");
    }
    if (!strcmp(names[0], "items")) {
      source_error(p->src, p->start, "items requires a count or collection");
    }
    return result;
  }
  unsigned used = 0, pos = 0;
  while (!take(p, ")")) {
    Parser look = *p;
    unsigned slot = pos;
    if (letter(*look.token)) {
      Text key = next(&look);
      if (take(&look, "=")) {
        *p = look;
        if (!strcmp(key, "count") && !strcmp(names[0], "items")) {
          key = "items";
        }
        for (slot = 0; slot < count && strcmp(names[slot], key); ++slot) {
        }
      }
    }
    if (slot >= count || (used & (1u << slot))) {
      source_error(p->src, p->start, "unexpected or duplicate composition argument");
    }
    used |= 1u << slot;
    pos = slot + 1;
    if (!names[slot][0]) {
      source_error(p->src, p->start, "unsupported composition argument");
    }
    Text value = (slots & (1u << slot)) && at(p, "{")
                     ? lambda_mode(p, layout ? layout : 1)
                     : expr(p, 0);
    if (single && strcmp(value, "null")) {
      value = fmt(p, "(($v:any)=>()=>$v)(%s)", value);
    }
    result = fmt(p, "%s%s:%s,", result, names[slot], value);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  if ((used & required) != required) {
    source_error(p->src, p->start,
                 "AlertDialog requires onDismissRequest and confirmButton");
  }
  if (layout) {
    int trailing = at(p, "{") && !p->newline;
    if ((used & slots) && trailing) {
      source_error(p->src, p->start, "duplicate layout content");
    }
    if (!(used & slots) && !trailing) {
      source_error(p->src, p->start, "missing layout content");
    }
  }
  if (!strcmp(names[0], "items") && !(used & 1u)) {
    source_error(p->src, p->start, "items requires a count or collection");
  }
  return result;
}

static Text lazy_args(Parser *p, const char *const *names, unsigned count, int single,
                      unsigned slots, int layout) {
  return slot_args(p, names, count, single, slots, layout, 0);
}

static Text scaffold_call(Parser *p, size_t site) {
  p->compose_used = 1;
  if (!p->rendering && !p->collecting) {
    source_error(p->src, site, "composable call outside composition: Scaffold");
  }
  const char *names[] = {"", "topBar", "bottomBar", "snackbarHost"};
  Text args = lazy_args(p, names, 4, 0, 14, 0);
  Text content = lambda_mode(p, 1);
  return fmt(p, "$scaffold($scope,'%u:%zu',{%s},%s)", p->file_id, site, args, content);
}

static Text lazy_interval(Parser *p, int many) {
  const char *names[] = {"items", "key", "contentType"};
  int builder = p->lazy_builder;
  p->lazy_builder = 0;
  Text args = lazy_args(p, names + !many, many ? 3 : 2, !many, 0, 0);
  Text content = lambda_mode(p, 1);
  p->lazy_builder = builder;
  return fmt(p, "$sections.push({%s%srender:%s})", many ? "" : "items:1,", args,
             content);
}

static Text lazy_column(Parser *p, size_t site) {
  p->compose_used = 1;
  if (!p->rendering && !p->collecting) {
    source_error(p->src, site, "composable call outside composition: LazyColumn");
  }
  const char *names[] = {"modifier",
                         "state",
                         "contentPadding",
                         "reverseLayout",
                         "verticalArrangement",
                         "horizontalAlignment",
                         "flingBehavior",
                         "userScrollEnabled",
                         "overscrollEffect"};
  Text options = lazy_args(p, names, sizeof names / sizeof *names, 0, 0, 0);
  int outer = p->lazy_builder;
  p->lazy_builder = 1;
  p->rendering = 0;
  Text body = block(p);
  p->rendering = 1;
  p->lazy_builder = outer;
  return fmt(p,
             "$column($scope,'%u:%zu',{%s},(()=>{const $sections:any[]=[];%s return "
             "$sections;})())",
             p->file_id, site, options, body);
}
