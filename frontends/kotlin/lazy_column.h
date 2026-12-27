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

static Text slot_args(Parser *, const char *const *, unsigned, int, unsigned, int,
                      unsigned);

/* Translate imported Foundation layout values only in the corresponding
 * argument position. Leave arbitrary expressions and chains to expr(). */
static Text layout_option(Parser *p, Text slot) {
  Parser q = *p;
  if (!letter(*q.token) || has(q.locals, q.token)) {
    return NULL;
  }
  Text owner = next(&q), path = lookup(q.type_imports, owner);
  if (((!strcmp(slot, "contentPadding") && layout_symbol(&q, owner, "PaddingValues")) ||
       (!strcmp(slot, "shape") && path &&
        !strcmp(path, "androidx.compose.foundation.shape.RoundedCornerShape"))) &&
      take(&q, "(") && digit(*q.token)) {
    Numeric kind;
    Text amount = primary(&q, &kind);
    if (!take(&q, ".")) {
      return NULL;
    }
    Text unit = lookup(q.type_imports, q.token);
    if (!unit || strcmp(unit, "androidx.compose.ui.unit.dp")) {
      return NULL;
    }
    next(&q);
    if (!take(&q, ")") || (!at(&q, ",") && !at(&q, ")"))) {
      return NULL;
    }
    *p = q;
    return amount;
  }
  if (!take(&q, ".") || !letter(*q.token)) {
    return NULL;
  }
  Text member = next(&q), value = NULL;
  if (!strcmp(slot, "colors") &&
      (path ? !strcmp(path, "androidx.compose.material3.CardDefaults")
            : q.material_star && !strcmp(owner, "CardDefaults")) &&
      !strcmp(member, "cardColors") && at(&q, "(")) {
    const char *keys[] = {"containerColor", "contentColor", "disabledContainerColor",
                          "disabledContentColor"};
    Text fields = slot_args(&q, keys, 4, 0, 0, 0, 0);
    *p = q;
    return fmt(p, "{%s}", fields);
  }
  if (!strcmp(slot, "colors") &&
      (path ? !strcmp(path, "androidx.compose.material3.ButtonDefaults")
            : q.material_star && !strcmp(owner, "ButtonDefaults")) &&
      (!strcmp(member, "buttonColors") || !strcmp(member, "filledTonalButtonColors") ||
       !strcmp(member, "textButtonColors") ||
       !strcmp(member, "outlinedButtonColors")) &&
      at(&q, "(")) {
    const char *keys[] = {"containerColor", "contentColor", "disabledContainerColor",
                          "disabledContentColor"};
    Text fields = slot_args(&q, keys, 4, 0, 0, 0, 0);
    *p = q;
    return fmt(p, "{%s}", fields);
  }
  if (!strcmp(slot, "modifier") && path &&
      !strcmp(path, "androidx.compose.ui.Modifier") && take(&q, "(") && take(&q, ")")) {
    if (layout_symbol(&q, member, "fillMaxWidth")) {
      value = "'width:100%'";
    }
    if (layout_symbol(&q, member, "fillMaxHeight")) {
      value = "'height:100%'";
    }
    if (layout_symbol(&q, member, "fillMaxSize")) {
      value = "'width:100%;height:100%'";
    }
  } else if (strstr(slot, "Arrangement") && layout_symbol(&q, owner, "Arrangement")) {
    if (!strcmp(member, "spacedBy") && take(&q, "(") && digit(*q.token)) {
      Numeric kind;
      Text amount = primary(&q, &kind);
      if (!take(&q, ".")) {
        return NULL;
      }
      Text unit = lookup(q.type_imports, q.token);
      if (!unit || strcmp(unit, "androidx.compose.ui.unit.dp")) {
        return NULL;
      }
      next(&q);
      if (take(&q, ")")) {
        value = amount;
      }
    } else {
      if (!strcmp(member, "Start") || !strcmp(member, "Top")) {
        value = "'start'";
      }
      if (!strcmp(member, "End") || !strcmp(member, "Bottom")) {
        value = "'end'";
      }
      if (!strcmp(member, "Center")) {
        value = "'center'";
      }
      if (!strcmp(member, "SpaceBetween")) {
        value = "'space-between'";
      }
      if (!strcmp(member, "SpaceAround")) {
        value = "'space-around'";
      }
      if (!strcmp(member, "SpaceEvenly")) {
        value = "'space-evenly'";
      }
    }
  } else if (strstr(slot, "Alignment") && path &&
             !strcmp(path, "androidx.compose.ui.Alignment")) {
    if (!strcmp(slot, "contentAlignment")) {
      const char *names[] = {"TopStart",    "TopCenter",    "TopEnd",
                             "CenterStart", "Center",       "CenterEnd",
                             "BottomStart", "BottomCenter", "BottomEnd"};
      const char *values[] = {"'top-start'",    "'top-center'",    "'top-end'",
                              "'center-start'", "'center'",        "'center-end'",
                              "'bottom-start'", "'bottom-center'", "'bottom-end'"};
      for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (!strcmp(member, names[i])) {
          value = values[i];
        }
      }
    } else {
      int horizontal = !strcmp(slot, "horizontalAlignment");
      if (!strcmp(member, horizontal ? "Start" : "Top")) {
        value = "'start'";
      }
      if (!strcmp(member, horizontal ? "End" : "Bottom")) {
        value = "'end'";
      }
      if (!strcmp(member, horizontal ? "CenterHorizontally" : "CenterVertically")) {
        value = "'center'";
      }
    }
  }
  if (!value || !(at(&q, ",") || at(&q, ")"))) {
    return NULL;
  }
  *p = q;
  return value;
}

/* The expected composable type also applies inside branches, for example
 * trailingIcon = if (visible) {{ TextButton(...) { ... } }} else null. */
static Text slot_value(Parser *p, int render) {
  if (at(p, "{")) {
    return lambda_mode(p, render);
  }
  if (!take(p, "if")) {
    return expr(p, 0);
  }
  enter(p);
  need(p, "(");
  Text condition = expr(p, 0);
  need(p, ")");
  Text branches[2];
  for (int i = 0; i < 2; i++) {
    if (i) {
      need(p, "else");
    }
    int block = take(p, "{");
    branches[i] = slot_value(p, render);
    if (block) {
      need(p, "}");
    }
  }
  p->depth--;
  return fmt(p, "(%s?%s:%s)", condition, branches[0], branches[1]);
}

/* Preserve source evaluation order, including named arguments. */
static Text slot_args(Parser *p, const char *const *names, unsigned count, int single,
                      unsigned slots, int layout, unsigned required) {
  Text result = "";
  const char *missing = !strcmp(names[0], "headlineContent")
                            ? "ListItem requires headlineContent"
                        : layout ? "button requires onClick"
                        : !strcmp(names[0], "value")
                            ? "OutlinedTextField requires value and onValueChange"
                            : "AlertDialog requires onDismissRequest and confirmButton";
  if (!take(p, "(")) {
    if (required) {
      source_error(p->src, p->start, "%s", missing);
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
    Text value = (layout || !strcmp(names[slot], "modifier"))
                     ? layout_option(p, names[slot])
                     : NULL;
    if (!value) {
      value = (slots & (1u << slot)) ? slot_value(p, layout ? layout : 1) : expr(p, 0);
    }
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
    source_error(p->src, p->start, "%s", missing);
  }
  if (layout) {
    int trailing = at(p, "{") && !p->newline;
    if ((used & slots) && trailing) {
      source_error(p->src, p->start, "duplicate layout content");
    }
    /* The content-free Box overload accepts only a modifier. */
    if (!(used & slots) && !trailing && !(layout == 4 && used == 1)) {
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
