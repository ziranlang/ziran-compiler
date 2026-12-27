/* A composable receives a retained child scope. Evaluate the arguments once,
 * before checking whether the child needs to run, including captured callbacks. */
static int content_mode(char slot) {
  return slot == 'F'   ? 5
         : slot == 'B' ? 4
         : slot == 'C' ? 2
         : slot == 'R' ? 3
                       : slot == 'c';
}

static int layout_symbol(Parser *p, Text n, Text symbol) {
  Text path = strchr(n, '.') ? n : lookup(p->type_imports, n);
  const char prefix[] = "androidx.compose.foundation.layout.";
  if (path) {
    return !strncmp(path, prefix, sizeof prefix - 1) &&
           !strcmp(path + sizeof prefix - 1, symbol);
  }
  return p->layout_star && !strcmp(n, symbol) && !has(p->results, n);
}

static Text compose_call(Parser *p, Text n, size_t site, Name *callee) {
  Text slots = callee->slots ? callee->slots : "";
  size_t arity = strlen(slots);
  if (!p->rendering && !p->collecting) {
    source_error(p->src, site, "composable call outside composition: %s", n);
  }
  Text args = "", use = "";
  unsigned count = 0;
  if (take(p, "(")) {
    while (!take(p, ")")) {
      Text arg = count < arity && content_mode(slots[count]) && at(p, "{")
                     ? lambda_mode(p, content_mode(slots[count]))
                     : expr(p, 0);
      args = fmt(p, "%s%s%s", args, count ? "," : "", arg);
      use = fmt(p, "%s,$a[%u]", use, count++);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (!p->newline && at(p, "{")) {
    /* A trailing lambda binds the last parameter after any omitted defaults. */
    while (count + 1 < arity && slots[count] == 'd') {
      args = fmt(p, "%s%sundefined", args, count ? "," : "");
      use = fmt(p, "%s,$a[%u]", use, count++);
    }
    Text fn = named_lambda(p, count < arity ? content_mode(slots[count]) : 0, n);
    args = fmt(p, "%s%s%s", args, count ? "," : "", fn);
    use = fmt(p, "%s,$a[%u]", use, count);
  }
  /* A replacement closure invalidates the group even with identical arguments. */
  if (callee->content > 1) {
    if (callee->content != p->layout_receiver) {
      source_error(p->src, site, "missing matching layout receiver");
    }
    use = fmt(p, ",$layout%s", use);
  }
  if (callee->content) {
    args = fmt(p, "%s%s%s", args, *args ? "," : "", n);
  }
  return fmt(
      p,
      "(($a:any[])=>$group($scope,'%u:%zu',null,$a,($child:any)=>%s($child%s)))([%s])",
      p->file_id, site, n, use, args);
}

#include "lazy_column.h"

static Text foundation_layout(Parser *p, Text n, size_t site) {
  if (layout_symbol(p, n, "Spacer")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "layout outside composition");
    }
    p->compose_used = p->box_used = 1;
    const char *names[] = {"modifier"};
    int previous = p->cached_spacer;
    p->cached_spacer = 0;
    Text args = slot_args(p, names, 1, 0, 0, SPACER_LAYOUT, 1);
    int cached = p->cached_spacer;
    p->cached_spacer = previous;
    if (cached) {
      p->material_used = 1;
      return fmt(p, "$material($scope,'%u:%zu','canvas',{%s})", p->file_id, site, args);
    }
    return fmt(p, "$box($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (layout_symbol(p, n, "FlowRow")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "layout outside composition");
    }
    p->compose_used = p->flow_used = 1;
    const char *names[] = {"modifier",
                           "horizontalArrangement",
                           "verticalArrangement",
                           "itemVerticalAlignment",
                           "",
                           "",
                           "content"};
    Text args = lazy_args(p, names, 7, 0, 64, 5);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, 5, n));
    }
    return fmt(p, "$flowRow($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (layout_symbol(p, n, "Box")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "layout outside composition");
    }
    p->compose_used = p->box_used = 1;
    const char *names[] = {"modifier", "contentAlignment", "", "content"};
    Text args = lazy_args(p, names, 4, 0, 8, 4);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, 4, n));
    }
    return fmt(p, "$box($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (layout_symbol(p, n, "Column") || layout_symbol(p, n, "Row")) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "layout outside composition");
    }
    int column = layout_symbol(p, n, "Column"), mode = column ? 2 : 3;
    const char *names[] = {
        "modifier", column ? "verticalArrangement" : "horizontalArrangement",
        column ? "horizontalAlignment" : "verticalAlignment", "content"};
    Text args = lazy_args(p, names, 4, 0, 8, mode);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, mode, n));
    }
    return fmt(p, "$linear($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               column ? "column" : "row", args);
  }
  return NULL;
}

static int material_symbol(Parser *p, Text n, Text symbol) {
  const char prefix[] = "androidx.compose.material3.";
  Text path = strchr(n, '.') ? n : lookup(p->type_imports, n);
  if (path) {
    return !strncmp(path, prefix, sizeof prefix - 1) &&
           !strcmp(path + sizeof prefix - 1, symbol);
  }
  return p->material_star && !strcmp(n, symbol) && !has(p->results, n);
}

static Text button_kind(Parser *p, Text name, Text path) {
  const char prefix[] = "androidx.compose.material3.";
  if (path) {
    if (strncmp(path, prefix, sizeof prefix - 1)) {
      return NULL;
    }
    name = path + sizeof prefix - 1;
  } else if (!p->material_star || has(p->results, name)) {
    return NULL;
  }
  if (!strcmp(name, "TextButton")) {
    return "text";
  }
  if (!strcmp(name, "Button")) {
    return "filled";
  }
  if (!strcmp(name, "OutlinedButton")) {
    return "outlined";
  }
  if (!strcmp(name, "FilledTonalButton")) {
    return "tonal";
  }
  return NULL;
}

/* A DrawScope is measured by the renderer. Its block cannot compose children. */
static int drawing_symbol(Parser *p, Text n, Text prefix, Text symbol) {
  Text path = lookup(p->type_imports, n);
  if (path) {
    return !strncmp(path, prefix, strlen(prefix)) &&
           !strcmp(path + strlen(prefix), symbol);
  }
  return !strcmp(n, symbol) && has(p->wildcards, prefix) && !has(p->results, n);
}

static Text drawing_call(Parser *p, Text n, size_t site) {
  if (drawing_symbol(p, n, "androidx.compose.foundation.", "Canvas")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "Canvas outside composition");
    }
    p->compose_used = p->material_used = 1;
    const char *slots[] = {"modifier"};
    Text args = slot_args(p, slots, 1, 0, 0, CANVAS_LAYOUT, 1);
    if (!at(p, "{")) {
      source_error(p->src, site, "Canvas requires onDraw");
    }
    Text draw = named_lambda(p, DRAW_LAMBDA, n);
    return fmt(p, "$material($scope,'%u:%zu','canvas',{%sonDraw:%s})", p->file_id, site,
               args, draw);
  }
  int offset = drawing_symbol(p, n, "androidx.compose.ui.geometry.", "Offset");
  if (offset || drawing_symbol(p, n, "androidx.compose.ui.geometry.", "Size")) {
    const char *xy[] = {"x", "y"}, *wh[] = {"width", "height"};
    Text args = slot_args(p, offset ? xy : wh, 2, 0, 0, 0, 3);
    return fmt(p, offset ? "({$offset:true,%s})" : "({%s})", args);
  }
  if (!has(p->locals, "$drawScope")) {
    return NULL;
  }
  if (drawing_symbol(p, n, "androidx.compose.ui.graphics.drawscope.", "Stroke")) {
    need(p, "(");
    if (take(p, "width")) {
      need(p, "=");
    }
    Text width = at(p, ")") ? "0" : expr(p, 0);
    take(p, ",");
    need(p, ")");
    return width;
  }
  if (has(p->results, n)) {
    return NULL;
  }
  int line = !strcmp(n, "drawLine"), circle = !strcmp(n, "drawCircle");
  if (!line && !circle && strcmp(n, "drawRect")) {
    return NULL;
  }
  const char *lines[] = {"color", "start", "end", "strokeWidth", "cap"};
  const char *circles[] = {"color", "radius", "center", "", "style"};
  const char *rects[] = {"color", "topLeft", "size", "", "style"};
  Text args = slot_args(p,
                        line     ? lines
                        : circle ? circles
                                 : rects,
                        5, 0, 0, 0, line ? 7 : 1);
  return fmt(p, "$draw.commands.push({kind:'%s',%s})",
             line     ? "line"
             : circle ? "circle"
                      : "rect",
             args);
}

static Text compose_builtin(Parser *p, Text n, size_t site) {
  Text drawing = drawing_call(p, n, site);
  if (drawing) {
    return drawing;
  }
  int slider = material_symbol(p, n, "Slider");
  if (slider || material_symbol(p, n, "Switch")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *sliders[] = {
        "value", "onValueChange",        "modifier", "enabled", "valueRange",
        "steps", "onValueChangeFinished"};
    const char *switches[] = {"checked", "onCheckedChange", "modifier", "", "enabled"};
    Text args = slot_args(p, slider ? sliders : switches, slider ? 7 : 5, 0, 0, 0, 3);
    return fmt(p, "$material($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               slider ? "slider" : "switch", args);
  }
  int bar = material_symbol(p, n, "NavigationBar"),
      item = material_symbol(p, n, "NavigationBarItem");
  if (bar || item || material_symbol(p, n, "FilterChip")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *bars[] = {
        "modifier", "containerColor", "contentColor", "tonalElevation", "", "content"};
    const char *items[] = {"selected",        "onClick", "icon",
                           "modifier",        "enabled", "label",
                           "alwaysShowLabel", "colors"};
    const char *chips[] = {"selected", "onClick",     "label",       "modifier",
                           "enabled",  "leadingIcon", "trailingIcon"};
    Text args = slot_args(p,
                          bar    ? bars
                          : item ? items
                                 : chips,
                          bar    ? 6
                          : item ? 8
                                 : 7,
                          0,
                          bar    ? 32
                          : item ? 36
                                 : 100,
                          bar ? 3 : 0, bar ? 0 : 7);
    if (bar && at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, 3, n));
    }
    return fmt(p, "$material($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               bar    ? "navigation"
               : item ? "destination"
                      : "filter",
               args);
  }
  if (material_symbol(p, n, "Text")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: Text");
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"text",     "modifier",   "color",      "fontSize",
                           "",         "fontWeight", "",           "letterSpacing",
                           "",         "textAlign",  "lineHeight", "overflow",
                           "softWrap", "maxLines",   "minLines",   "",
                           "style"};
    Text args = slot_args(p, names, sizeof names / sizeof *names, 0, 0, 0, 1);
    return fmt(p, "$material($scope,'%u:%zu','text',{%s})", p->file_id, site, args);
  }
  Text imported = strchr(n, '.') ? n : lookup(p->type_imports, n);
  if (imported ? !strcmp(imported, "androidx.compose.material3.OutlinedTextField")
               : p->material_star && !strcmp(n, "OutlinedTextField") &&
                     !has(p->results, n)) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->field_used = 1;
    /* The string overload passes only the new string to onValueChange. */
    const char *names[] = {"value",
                           "onValueChange",
                           "modifier",
                           "enabled",
                           "readOnly",
                           "",
                           "label",
                           "placeholder",
                           "leadingIcon",
                           "trailingIcon",
                           "",
                           "",
                           "supportingText",
                           "isError",
                           "visualTransformation",
                           "keyboardOptions",
                           "",
                           "singleLine",
                           "maxLines",
                           "minLines"};
    Text args = slot_args(p, names, 20, 0, 0x13c0, 0, 3);
    return fmt(p, "$outlinedField($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (material_symbol(p, n, "ListItem")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"headlineContent",   "modifier",       "overlineContent",
                           "supportingContent", "leadingContent", "trailingContent"};
    Text args = slot_args(p, names, 6, 0, 0x3d, 0, 1);
    return fmt(p, "$material($scope,'%u:%zu','list-item',{%s})", p->file_id, site,
               args);
  }
  int theme = material_symbol(p, n, "MaterialTheme"),
      card = material_symbol(p, n, "Card");
  if (theme || card || material_symbol(p, n, "Surface")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *theme_args[] = {"colorScheme", "shapes", "typography", "content"};
    const char *card_args[] = {"modifier", "shape", "colors", "", "", "content"};
    const char *surface_args[] = {"modifier", "shape", "color", "contentColor",
                                  "",         "",      "",      "content"};
    unsigned count = theme ? 4 : card ? 6 : 8;
    int mode = card ? 2 : 1;
    Text args = lazy_args(p,
                          theme  ? theme_args
                          : card ? card_args
                                 : surface_args,
                          count, 0, 1u << (count - 1), mode);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, mode, n));
    }
    return fmt(p, "$material($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               theme  ? "theme"
               : card ? "card"
                      : "surface",
               args);
  }
  if (material_symbol(p, n, "Icon")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"imageVector", "contentDescription", "modifier", "tint"};
    Text args = slot_args(p, names, 4, 0, 0, 0, 3);
    return fmt(p, "$material($scope,'%u:%zu','icon',{%s})", p->file_id, site, args);
  }
  if (material_symbol(p, n, "HorizontalDivider")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"modifier", "thickness", "color"};
    Text args = slot_args(p, names, 3, 0, 0, 0, 0);
    return fmt(p, "$material($scope,'%u:%zu','divider',{%s})", p->file_id, site, args);
  }
  if (material_symbol(p, n, "IconButton")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->button_used = 1;
    const char *names[] = {"onClick", "modifier", "enabled", "colors", "", "content"};
    Text args = slot_args(p, names, 6, 0, 32, 1, 1);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, 1, n));
    }
    return fmt(p, "$button($scope,'%u:%zu','icon',{%s})", p->file_id, site, args);
  }
  Text variant = button_kind(p, n, imported);
  if (variant) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->button_used = 1;
    /* The action runs on activation. Only the RowScope content composes. */
    const char *names[] = {"onClick", "modifier", "enabled",        "shape", "colors",
                           "",        "",         "contentPadding", "",      "content"};
    Text args = slot_args(p, names, 10, 0, 1u << 9, 3, 1);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, 3, n));
    }
    return fmt(p, "$button($scope,'%u:%zu','%s',{%s})", p->file_id, site, variant,
               args);
  }
  if (p->activity_receiver &&
      (imported
           ? !strcmp(imported, "androidx.activity.compose.setContent")
           : (p->activity_star && !strcmp(n, "setContent") && !has(p->results, n)))) {
    p->compose_used = 1;
    if (take(p, "(")) {
      need(p, ")");
    }
    Text content = named_lambda(p, 1, n);
    return fmt(p,
               "this.setContent(($hostScope:any)=>{$bindCompositionContext($hostScope,"
               "this);return (%s)($hostScope);})",
               content);
  }
  if (imported
          ? !strcmp(imported, "androidx.compose.material3.AlertDialog")
          : (p->material_star && !strcmp(n, "AlertDialog") && !has(p->results, n))) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: AlertDialog");
    }
    p->compose_used = p->dialog_used = 1;
    /* Modifier occupies the third position. Dismissal is an event, whereas
     * the buttons, icon, title and body are independently composed slots. */
    const char *names[] = {"onDismissRequest",
                           "confirmButton",
                           "",
                           "dismissButton",
                           "icon",
                           "title",
                           "text"};
    Text args = slot_args(p, names, 7, 0, 0x7a, 0, 3);
    return fmt(p, "$dialog($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (imported ? !strcmp(imported, "androidx.compose.material3.Scaffold")
               : (p->material_star && !strcmp(n, "Scaffold") && !has(p->results, n))) {
    return scaffold_call(p, site);
  }
  int resume =
      imported
          ? !strcmp(imported, "androidx.lifecycle.compose.LifecycleResumeEffect")
          : !strcmp(n, "LifecycleResumeEffect") &&
                has(p->wildcards, "androidx.lifecycle.compose.") && !has(p->results, n);
  if (resume || runtime_symbol(p, n, "DisposableEffect")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "effect outside composition: %s", n);
    }
    p->compose_used = 1;
    need(p, "(");
    Text keys = "";
    unsigned count = 0;
    while (!take(p, ")")) {
      Parser look = *p;
      if (take(&look, fmt(p, "key%u", count + 1)) && take(&look, "=")) {
        *p = look;
      }
      Text key = expr(p, 0);
      keys = fmt(p, "%s%s%s", keys, count++ ? "," : "", key);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    if (!count) {
      source_error(p->src, site, "%s requires a key", n);
    }
    if (resume) {
      p->resume_used = 1;
      Text work = named_lambda(p, RESUME_LAMBDA, n);
      return fmt(p,
                 "$composeEffect($scope,'%u:%zu',[%s],()=>$observeResume($windowState,$"
                 "onWindowState,()=>$disposeResult(%s)))",
                 p->file_id, site, keys, work);
    }
    Text work = named_lambda(p, DISPOSABLE_LAMBDA, n);
    return fmt(p, "$composeEffect($scope,'%u:%zu',[%s],()=>$disposeResult(%s))",
               p->file_id, site, keys, work);
  }
  int producer = runtime_symbol(p, n, "produceState");
  if (producer || runtime_symbol(p, n, "LaunchedEffect")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "effect outside composition: %s", n);
    }
    p->effect_used = p->coroutine_used = p->compose_used = 1;
    if (producer && take(p, "<")) {
      type(p);
      need(p, ">");
    }
    need(p, "(");
    Text initial = NULL, keys = "";
    if (producer) {
      Parser look = *p;
      if (take(&look, "initialValue") && take(&look, "=")) {
        *p = look;
      }
      initial = expr(p, 0);
      if (!at(p, ")")) {
        need(p, ",");
      }
    }
    while (!take(p, ")")) {
      Text key = expr(p, 0);
      keys = fmt(p, "%s%s%s", keys, *keys ? "," : "", key);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    if (!producer && !*keys) {
      source_error(p->src, site, "LaunchedEffect requires a key");
    }
    Name *saved = p->locals;
    if (producer) {
      bind_name(p, &p->locals, "value");
      p->locals->access = "$producer.value";
    }
    Text work = named_lambda(p, SUSPEND_LAMBDA, n);
    p->locals = saved;
    if (producer) {
      return fmt(p, "$produce($scope,'%u:%zu',%s,[%s],($producer:any)=>%s)", p->file_id,
                 site, initial, keys, work);
    }
    return fmt(p, "$composeEffect($scope,'%u:%zu',[%s],()=>$launchEffect(%s))",
               p->file_id, site, keys, work);
  }
  if (runtime_symbol(p, n, "key")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "key outside composition");
    }
    p->compose_used = 1;
    Text keys = at(p, "(") ? arguments(p) : "";
    Text content = named_lambda(p, 1, n);
    return fmt(p, "$keyed($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, content);
  }
  Text result = foundation_layout(p, n, site);
  if (result) {
    return result;
  }
  if (lazy_symbol(p, n, "LazyColumn")) {
    return lazy_column(p, site);
  }
  if (p->lazy_builder && !strcmp(n, "item")) {
    return lazy_interval(p, 0);
  }
  if (p->lazy_builder && (!strcmp(n, "items") || lazy_symbol(p, n, "items"))) {
    return lazy_interval(p, 1);
  }
  if (imported ? !strcmp(imported, "androidx.compose.runtime.saveable.rememberSaveable")
               : (p->saveable_star && !strcmp(n, "rememberSaveable") &&
                  !has(p->results, n))) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "rememberSaveable outside composition");
    }
    Text keys = at(p, "(") ? arguments(p) : "";
    Parser init = *p;
    need(&init, "{");
    if (!runtime_symbol(&init, init.token, "mutableStateOf") &&
        !runtime_symbol(&init, init.token, "mutableIntStateOf") &&
        !runtime_symbol(&init, init.token, "mutableLongStateOf")) {
      source_error(p->src, site, "expected mutable state in rememberSaveable");
    }
    return fmt(p, "$saveState($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys,
               lambda(p));
  }
  if (foundation_member(p, n, "rememberScrollState")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "rememberScrollState outside composition");
    }
    need(p, "(");
    Text initial = "0";
    if (!at(p, ")")) {
      Parser named = *p;
      if (take(&named, "initial") && take(&named, "=")) {
        *p = named;
      }
      initial = expr(p, 0);
      take(p, ",");
    }
    need(p, ")");
    p->compose_used = 1;
    return fmt(p,
               "(($initial:number)=>$saveState($scope,'%u:%zu',[],()=>new "
               "$KState($initial)))(%s)",
               p->file_id, site, initial);
  }
  if (runtime_symbol(p, n, "rememberCoroutineScope")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "rememberCoroutineScope outside composition");
    }
    need(p, "(");
    if (!take(p, ")") || (!p->newline && at(p, "{"))) {
      source_error(p->src, site, "unsupported custom rememberCoroutineScope context");
    }
    p->compose_used = p->jobs_used = 1;
    return fmt(
        p,
        "$remember($scope,'%u:%zu',[],()=>new $KScope($kMain),($s:any)=>$s.cancel())",
        p->file_id, site);
  }
  if (runtime_symbol(p, n, "remember")) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "remember outside composition");
    }
    Text keys = at(p, "(") ? arguments(p) : "";
    Text init = lambda(p);
    return fmt(p, "$remember($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, init);
  }
  if (runtime_symbol(p, n, "mutableStateOf") ||
      runtime_symbol(p, n, "mutableIntStateOf") ||
      runtime_symbol(p, n, "mutableLongStateOf")) {
    p->compose_used = 1;
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    need(p, "(");
    Text value = expr(p, 0);
    take(p, ",");
    need(p, ")");
    return fmt(p, "new $KState(%s)", value);
  }
  return NULL;
}

/* Reads through Kotlin delegates and .value must observe the currently
 * rendering group. Restore the caller on every return and exceptional exit.
 * Deferred events run outside this stack and never subscribe a stale scope. */
static const char effect_support[] =
    "function $launchEffect(work:any){\n"
    "const iterator=work();let complete=false,version=0;\n"
    "const cancellation={$exception:'CancellationException',message:'Effect left "
    "composition'};\n"
    "function step(value:any,failed:boolean){\n"
    "while(!complete){\n"
    "let result:any;\n"
    "try{result=failed?iterator.throw(value):iterator.next(value);}\n"
    "catch(error:any){complete=true;if(error===cancellation)return;throw error;}\n"
    "if(result.done){complete=true;return;}\n"
    "const ticket=++version;let inside=true,resumed=false;\n"
    "function resume(next:any,bad:boolean){\n"
    "if(complete||version!==ticket)return;\n"
    "if(resumed)throw {$exception:'IllegalStateException',message:'Already resumed'};\n"
    "resumed=true;if(inside){value=next;failed=bad;}else step(next,bad);\n"
    "}\n"
    "try{result.value({context:$emptyContext,resume:(v:any)=>resume(v,false),"
    "resumeWithException:(e:any)=>resume(e,true)});}\n"
    "catch(e:any){inside=false;value=e;failed=true;continue;}\n"
    "inside=false;if(!resumed)return;\n"
    "}\n"
    "}\n"
    "step(undefined,false);\n"
    "return ()=>{if(!complete){version++;step(cancellation,true);}};\n"
    "}\n"
    "function $produce(scope:any,site:string,initial:any,keys:any[],build:any){\n"
    "const state=$remember(scope,site+':value',[],()=>new $KState(initial));\n"
    "$composeEffect(scope,site,keys,()=>$launchEffect(build(state)));return state;\n"
    "}\n";

static const char compose_support[] =
    "import { composeEffect as $composeEffect } from 'ziran/ui/composition';\n"
    "function $disposeResult(start:()=>{$cleanup:()=>void}){return start().$cleanup;}\n"
    "import {compositionContext as $compositionContext,bindCompositionContext as "
    "$bindCompositionContext,emitLazyColumn as $column,emitScaffold as "
    "$scaffold,composeGroup as "
    "$group,composeKeyed as $keyed,emitLinear as $linear,remember as "
    "$remember,rememberSaveableState as "
    "$saveCell,mutableState as $state,"
    "readState as $read,writeState as $write} from 'ziran/ui/composition';\n"
    "let $current:any=null;"
    "class $KState "
    "{s:any;constructor(v:any,cell?:any){this.s=cell===undefined?$state(v):cell;}"
    "get value():any{return $read($current,this.s);}"
    "set value(v:any){$write(this.s,v);}"
    "getValue(owner:any,prop:any):any{return this.value;}"
    "setValue(owner:any,prop:any,v:any){this.value=v;}}\n"
    "function $saveState(scope:any,site:string,keys:any[],init:any){"
    "const cell=$saveCell(scope,site,keys,()=>init().s);"
    "return $remember(scope,site+':delegate',[cell],()=>new $KState(null,cell));}\n";
