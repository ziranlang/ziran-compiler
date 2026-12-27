/* A data class's copy parameters follow the primary constructor. Evaluate
 * overrides in source order, even if their declaration order differs. */
static Text data_call(Parser *p, Text owner, Text receiver, Text dot) {
  Text names = owner ? lookup(p->data_fields, owner) : NULL;
  if (!names || !at(p, "(")) {
    return NULL;
  }
  size_t count = 0;
  for (Text c = names; *c; c++) {
    count += *c == ',';
  }
  Text *values = source_alloc(p->src->arena, (count + 1) * sizeof *values);
  memset(values, 0, (count + 1) * sizeof *values);
  Text inputs = "", params = "";
  size_t index = 0, last = 0;
  int reordered = 0;
  need(p, "(");
  while (!take(p, ")")) {
    size_t slot = index;
    Parser look = *p;
    Text key = letter(*look.token) ? next(&look) : NULL;
    if (key && take(&look, "=")) {
      slot = 0;
      for (Text c = names; *c; slot++) {
        Text end = strchr(c, ',');
        if ((size_t)(end - c) == strlen(key) && !strncmp(c, key, end - c)) {
          break;
        }
        c = end + 1;
      }
      if (slot == count) {
        source_error(p->src, p->start, "unknown data class parameter %s", key);
      }
      reordered |= slot != index;
      *p = look;
    } else if (reordered) {
      source_error(p->src, p->start, "expected named argument");
    }
    if (slot >= count || values[slot]) {
      source_error(p->src, p->start, "extra or duplicate data class argument");
    }
    Text value = expr(p, 0);
    Text param = fmt(p, "$v%zu", index);
    inputs = fmt(p, "%s%s%s", inputs, index ? "," : "", value);
    params = fmt(p, "%s%s%s:any", params, index ? "," : "", param);
    values[slot] = param;
    if (slot + 1 > last) {
      last = slot + 1;
    }
    index++;
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  Text target = receiver ? fmt(p, "%s%scopy", receiver, dot) : fmt(p, "new %s", owner);
  if (!p->newline && at(p, "{")) {
    if (last >= count || values[count - 1]) {
      source_error(p->src, p->start, "extra trailing data class argument");
    }
    Text lambda = named_lambda(p, 0, receiver ? "copy" : owner);
    inputs = fmt(p, "%s%s%s", inputs, index ? "," : "", lambda);
    params = fmt(p, "%s%s$last:any", params, index ? "," : "");
    values[count - 1] = "$last";
    reordered |= index != count - 1;
    last = count;
  }
  if (!reordered) {
    return fmt(p, "%s(%s)", target, inputs);
  }
  Text ordered = "";
  for (size_t i = 0; i < last; i++) {
    ordered =
        fmt(p, "%s%s%s", ordered, i ? "," : "", values[i] ? values[i] : "undefined");
  }
  if (receiver) {
    return fmt(p, "(($obj:any,%s)=>$obj%scopy(%s))(%s,%s)", params, dot, ordered,
               receiver, inputs);
  }
  return fmt(p, "((%s)=>new %s(%s))(%s)", params, owner, ordered, inputs);
}
