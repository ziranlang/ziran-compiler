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

  /* Arguments run in source order. Each parameter then reads its own value, so
   * named arguments may skip defaults or change places. */
  enum { MAX_PARAMETERS = 32 };

  unsigned placed[MAX_PARAMETERS] = {0};
  if (arity > MAX_PARAMETERS) {
    source_error(p->src, site, "too many composable parameters");
  }
  Text args = "", use = "";
  unsigned count = 0, slot = 0;
  if (take(p, "(")) {
    while (!take(p, ")")) {
      Parser look = *p;
      Text key = letter(*look.token) ? next(&look) : "";
      if (callee->parameters && take(&look, "=")) {
        *p = look;
        slot = 0;
        for (Text item = callee->parameters; *item; slot++) {
          size_t length = strcspn(item, ",");
          if (strlen(key) == length && !strncmp(item, key, length)) {
            break;
          }
          item += length + 1;
        }
        if (slot >= arity) {
          source_error(p->src, p->start, "unknown composable argument %s", key);
        }
      }
      if (slot < arity && placed[slot]) {
        source_error(p->src, p->start, "duplicate composable argument");
      }
      Text arg = slot < arity && content_mode(slots[slot]) && at(p, "{")
                     ? lambda_mode(p, content_mode(slots[slot]))
                     : expr(p, 0);
      args = fmt(p, "%s%s%s", args, count ? "," : "", arg);
      count++;
      if (slot < arity) {
        placed[slot] = count;
      } else {
        use = fmt(p, "%s,$a[%u]", use, count - 1);
      }
      slot++;
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (!p->newline && at(p, "{")) {
    /* A trailing lambda binds the last parameter after any omitted defaults. */
    slot = arity ? (unsigned)arity - 1 : 0;
    Text fn = named_lambda(p, arity ? content_mode(slots[slot]) : 0, n);
    if (arity && placed[slot]) {
      source_error(p->src, site, "duplicate composable argument");
    }
    args = fmt(p, "%s%s%s", args, count ? "," : "", fn);
    count++;
    if (arity) {
      placed[slot] = count;
    } else {
      use = fmt(p, "%s,$a[%u]", use, count - 1);
    }
  }
  size_t used = arity;
  while (used && !placed[used - 1]) {
    used--;
  }
  Text values = "";
  for (size_t i = 0; i < used; i++) {
    values = placed[i] ? fmt(p, "%s,$a[%u]", values, placed[i] - 1)
                       : fmt(p, "%s,undefined", values);
  }
  use = fmt(p, "%s%s", values, use);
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
  if (drawing_symbol(p, n, "androidx.compose.ui.viewinterop.", "AndroidView")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "AndroidView outside composition");
    }
    camera_use(p);
    p->android_view_used = p->compose_used = p->box_used = 1;
    const char *names[] = {"factory", "modifier", "onRelease", "update"};
    Text args = slot_args(p, names, 4, 0, 0, 0, 1);
    return fmt(p, "$androidView($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (runtime_symbol(p, n, "rememberUpdatedState")) {
    p->compose_used = 1;
    return fmt(p,
               "(($v:any)=>{const $s=$remember($scope,'%u:%zu',[],()=>new "
               "$KState($v));$s.value=$v;return $s;})(%s)",
               p->file_id, site, arguments(p));
  }
  Text drawing = drawing_call(p, n, site);
  if (drawing) {
    return drawing;
  }
  if (material_symbol(p, n, "LinearProgressIndicator")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"progress", "modifier", "color", "trackColor"};
    Text args = slot_args(p, names, 4, 0, 0, 0, 1);
    return fmt(p, "$material($scope,'%u:%zu','linear-progress',{%s})", p->file_id, site,
               args);
  }
  int slider = material_symbol(p, n, "Slider");
  int checkbox = material_symbol(p, n, "Checkbox");
  if (slider || checkbox || material_symbol(p, n, "Switch")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *sliders[] = {
        "value", "onValueChange",        "modifier", "enabled", "valueRange",
        "steps", "onValueChangeFinished"};
    const char *switches[] = {"checked", "onCheckedChange", "modifier", "", "enabled"};
    const char *boxes[] = {"checked", "onCheckedChange", "modifier", "enabled"};
    Text args = slot_args(p,
                          slider     ? sliders
                          : checkbox ? boxes
                                     : switches,
                          slider     ? 7
                          : checkbox ? 4
                                     : 5,
                          0, 0, 0, 3);
    return fmt(p, "$material($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               slider     ? "slider"
               : checkbox ? "checkbox"
                          : "switch",
               args);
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
  if (drawing_symbol(p, n, "androidx.compose.ui.res.", "painterResource") ||
      !strcmp(n, "androidx.compose.ui.res.painterResource")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    need(p, "(");
    Parser named = *p;
    if (take(&named, "id") && take(&named, "=")) {
      *p = named;
    }
    /* tools/android_resources.py declares one image per bundled drawable. */
    if (!take(p, "R") || !take(p, ".") || !take(p, "drawable") || !take(p, ".")) {
      source_error(p->src, p->start, "painterResource requires R.drawable");
    }
    Text image = fmt(p, "zxDrawable_%s", name(p));
    bind_name(p, &p->references, image);
    take(p, ",");
    need(p, ")");
    return image;
  }
  if (drawing_symbol(p, n, "androidx.compose.foundation.", "Image")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = 1;
    const char *names[] = {"painter", "contentDescription", "modifier", "alignment",
                           "contentScale"};
    Text args = slot_args(p, names, 5, 0, 0, 0, 3);
    return fmt(p, "$material($scope,'%u:%zu','image',{%s})", p->file_id, site, args);
  }
  if (material_symbol(p, n, "SnackbarHostState")) {
    need(p, "(");
    need(p, ")");
    p->compose_used = p->mutex_used = p->snackbar_used = p->button_used = 1;
    return "new $KSnackbarHostState()";
  }
  if (material_symbol(p, n, "SnackbarHost")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: %s", n);
    }
    p->compose_used = p->material_used = p->effect_used = p->jobs_used = 1;
    p->mutex_used = p->snackbar_used = p->button_used = 1;
    const char *names[] = {"hostState", "modifier"};
    Text args = slot_args(p, names, 2, 0, 0, 0, 1);
    return fmt(p, "$snackbarHost($scope,'%u:%zu',{%s})", p->file_id, site, args);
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
  if (drawing_symbol(p, n, "androidx.activity.compose.", "BackHandler")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "BackHandler outside composition");
    }
    p->compose_used = 1;
    const char *names[] = {"enabled", "onBack"};
    Text args = slot_args(p, names, 2, 0, 0, 0, 0);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%sonBack:%s", args, named_lambda(p, 0, n));
    }
    return fmt(p, "$backHandler($scope,'%u:%zu',{%s})", p->file_id, site, args);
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
  if (drawing_symbol(p, n, "androidx.activity.compose.",
                     "rememberLauncherForActivityResult")) {
    Parser q = *p;
    if (take(&q, "(")) {
      Parser named = q;
      if (take(&named, "contract") && take(&named, "=")) {
        q = named;
      }
      Parser custom = q;
      Text contracts = next(&q);
      if (drawing_symbol(&q, contracts, "androidx.health.connect.client.",
                         "PermissionController") &&
          take(&q, ".") && take(&q, "createRequestPermissionResultContract") &&
          take(&q, "(") && take(&q, ")") && take(&q, ")")) {
        Text callback = named_lambda(&q, 0, n);
        *p = q;
        p->compose_used = p->activity_launcher_used = p->activity_result_used =
            p->android_context = p->intent_used = p->map_used = 1;
        health_type(p, contracts, lookup(p->type_imports, contracts));
        return fmt(p,
                   "$resultLauncher($scope,'%u:%zu',%s,(input:any)=>input,(r:any)=>$"
                   "kSet(r.value),$hcCall)",
                   p->file_id, site, callback);
      }
      if (lookup(p->source_types, contracts) && at(&q, "(")) {
        if (!p->rendering && !p->collecting) {
          source_error(p->src, site, "activity launcher outside composition");
        }
        Text contract = expr(&custom, 0);
        need(&custom, ")");
        Text callback = named_lambda(&custom, 0, n);
        *p = custom;
        p->compose_used = p->activity_launcher_used = p->activity_result_used =
            p->android_context = p->intent_used = p->map_used = 1;
        return fmt(p, "$customDocument($scope,'%u:%zu',%s,%s)", p->file_id, site,
                   contract, callback);
      }
      if (drawing_symbol(&q, contracts, "androidx.activity.result.contract.",
                         "ActivityResultContracts") &&
          take(&q, ".")) {
        int multiple = take(&q, "RequestMultiplePermissions");
        int single = !multiple && take(&q, "RequestPermission");
        Text handler = multiple                             ? "$multiplePermissions"
                       : single                             ? "$singlePermission"
                       : take(&q, "OpenDocument")           ? "$openDocument"
                       : take(&q, "OpenDocumentTree")       ? "$openTree"
                       : take(&q, "CreateDocument")         ? "$createDocument"
                       : take(&q, "StartActivityForResult") ? "$startForResult"
                                                            : NULL;
        if (handler) {
          if (!p->rendering && !p->collecting) {
            source_error(p->src, site, "activity launcher outside composition");
          }
          need(&q, "(");
          Text argument = "";
          if (!strcmp(handler, "$createDocument")) {
            named = q;
            if (take(&named, "mimeType") && take(&named, "=")) {
              q = named;
            }
            argument = fmt(&q, ",%s", at(&q, ")") ? "'*/*'" : expr(&q, 0));
            take(&q, ",");
          }
          need(&q, ")");
          int inside = take(&q, ",") && !at(&q, ")");
          if (inside) {
            named = q;
            if (take(&named, "onResult") && take(&named, "=")) {
              q = named;
            }
          } else {
            need(&q, ")");
          }
          if (!inside && !at(&q, "{")) {
            source_error(q.src, q.start, "activity launcher requires onResult");
          }
          Text callback = at(&q, "{") ? named_lambda(&q,
                                                     single     ? GRANT_LAMBDA
                                                     : multiple ? GRANTS_LAMBDA
                                                                : 0,
                                                     n)
                                      : expr(&q, 0);
          if (inside) {
            take(&q, ",");
            need(&q, ")");
          }
          *p = q;
          p->compose_used = p->map_used = 1;
          if (multiple || single) {
            p->permission_used = 1;
          } else {
            p->activity_launcher_used = p->activity_result_used = p->intent_used =
                p->android_context = 1;
          }
          return fmt(p, "%s($scope,'%u:%zu',%s%s)", handler, p->file_id, site, callback,
                     argument);
        }
      }
    }
  }
  int resume =
      imported
          ? !strcmp(imported, "androidx.lifecycle.compose.LifecycleResumeEffect")
          : !strcmp(n, "LifecycleResumeEffect") &&
                has(p->wildcards, "androidx.lifecycle.compose.") && !has(p->results, n);
  int start =
      drawing_symbol(p, n, "androidx.lifecycle.compose.", "LifecycleStartEffect");
  if (start || resume || runtime_symbol(p, n, "DisposableEffect")) {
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
    if (start) {
      p->lifecycle_used = p->state_flow_used = 1;
      Text work = named_lambda(p, START_LAMBDA, n);
      return fmt(p,
                 "$composeEffect($scope,'%u:%zu',[%s],()=>$whileActive($getLifeOwner(),"
                 "$KLife.STARTED,()=>$disposeResult(%s)))",
                 p->file_id, site, keys, work);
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
    p->effect_used = p->jobs_used = p->coroutine_used = p->compose_used = 1;
    if (producer && take(p, "<")) {
      type(p);
      need(p, ">");
    }
    need(p, "(");
    Text initial = NULL, keys = "";
    Numeric initial_kind = NON_NUMERIC;
    if (producer) {
      Parser look = *p;
      if (take(&look, "initialValue") && take(&look, "=")) {
        *p = look;
      }
      initial = typed_expr(p, 0, &initial_kind);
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
      p->locals->numeric = initial_kind;
    }
    Text work = named_lambda(p, SUSPEND_LAMBDA, n);
    p->locals = saved;
    if (producer) {
      return hold_number(p,
                         fmt(p, "$produce($scope,'%u:%zu',%s,[%s],($producer:any)=>%s)",
                             p->file_id, site, initial, keys, work),
                         initial_kind);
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
    Text saved = lambda(p);
    return carry_element(
        p, saved,
        fmt(p, "$saveState($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, saved));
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
  if (lazy_symbol(p, n, "rememberLazyListState")) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "rememberLazyListState outside composition");
    }
    need(p, "(");
    Text initial = "0";
    if (!at(p, ")")) {
      Parser named = *p;
      if (take(&named, "initialFirstVisibleItemIndex") && take(&named, "=")) {
        *p = named;
      }
      initial = expr(p, 0);
      take(p, ",");
    }
    need(p, ")");
    p->compose_used = p->list_state_used = 1;
    return fmt(p, "$listState($scope,'%u:%zu',%s)", p->file_id, site, initial);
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
    Text result =
        fmt(p, "$remember($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, init);
    carry_element(p, init, result);
    return collection_expression(p->map_expressions, init)
               ? collection_result(p, &p->map_expressions, result)
               : result;
  }
  if (runtime_symbol(p, n, "mutableStateMapOf")) {
    Text types = "any,any", item = NULL;
    if (take(p, "<")) {
      Text key = type(p);
      need(p, ",");
      item = p->token;
      Text value = type(p);
      need(p, ">");
      types = fmt(p, "%s,%s", key, value);
    }
    p->map_used = p->compose_used = 1;
    Text result =
        fmt(p, "new $KMap<%s>([%s],false,$mapObserver())", types, arguments(p));
    if (item && !strcmp(item, "List") && !lookup(p->source_types, item)) {
      collection_result(p, &p->list_maps, result);
    }
    return collection_result(p, &p->map_expressions, result);
  }
  if (runtime_symbol(p, n, "derivedStateOf")) {
    p->compose_used = 1;
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    int wrapped = take(p, "(") && !take(p, ")");
    if (wrapped && take(p, "calculation")) {
      need(p, "=");
    }
    if (!at(p, "{")) {
      source_error(p->src, site, "expected derived state calculation");
    }
    Text calculate = named_lambda(p, 0, n);
    if (wrapped) {
      take(p, ",");
      need(p, ")");
    }
    return fmt(p, "new $KDerived(%s)", calculate);
  }
  if (runtime_symbol(p, n, "mutableStateOf") ||
      runtime_symbol(p, n, "mutableIntStateOf") ||
      runtime_symbol(p, n, "mutableLongStateOf")) {
    p->compose_used = 1;
    Text declared = NULL;
    Numeric held = NON_NUMERIC, initial;
    if (take(p, "<")) {
      held = numeric_type(p->token);
      declared = type(p);
      need(p, ">");
    }
    need(p, "(");
    Text value = typed_expr(p, 0, &initial);
    held = !strcmp(n, "mutableLongStateOf") ? WIDE_INTEGER : declared ? held : initial;
    take(p, ",");
    need(p, ")");
    if (declared && (!strcmp(declared, "string|null") || !strcmp(declared, "string"))) {
      return collection_result(p, &p->string_expressions,
                               fmt(p, "new $KState(%s as %s)", value, declared));
    }
    return hold_number(p, carry_element(p, value, fmt(p, "new $KState(%s)", value)),
                       held);
  }
  return NULL;
}

/* The position is shared with the mounted list. See list_position in the UI
 * module for its format. */
static const char list_state_support[] =
    "class $KLazyListState{constructor(public s:any){}\n"
    "get firstVisibleItemIndex():number{"
    "return Math.floor($observe(this.s)/1048576);}\n"
    "requestScrollToItem(index:number):void{$scrollList(this.s,index);}}\n"
    "function $listState(scope:any,site:string,index:number):any{"
    "const cell=$saveCell(scope,site,[],()=>$state(index*1048576));"
    "return $remember(scope,site+':list',[cell],()=>new $KLazyListState(cell));}\n";

/* Waiting callers show their messages in turn. The host dismisses each one,
 * and cancelling the caller hides its message through the same cleanup. */
static const char snackbar_support[] =
    "class $KSnackbarHostState{\n"
    "mutex=new $KMutex();shown:any=new $KState(null);\n"
    "get currentSnackbarData():any{return this.shown.value;}\n"
    "*showSnackbar(options:any):Generator<any,any,any>{\n"
    "yield* this.mutex.lock();\n"
    "try{return yield (c:any)=>{const job=c.context&&c.context.job;let open=true;\n"
    "if(job&&job.isCancelled){c.resumeWithException(job.cause);return;}\n"
    "if(job)job.cancelWait=()=>{open=false;c.resumeWithException(job.cause);};\n"
    "const finish=(result:string)=>{if(!open)return;open=false;"
    "if(job)job.cancelWait=null;c.resume(result);};"
    "const actionLabel=options.actionLabel??null;"
    "const duration=options.duration??(actionLabel===null?'Short':'Indefinite');"
    "const visuals={message:options.message,actionLabel,duration,"
    "withDismissAction:options.withDismissAction??false};"
    "this.shown.value={...visuals,visuals,dismiss:()=>finish('Dismissed'),"
    "performAction:()=>finish('ActionPerformed')};};}\n"
    "finally{this.shown.value=null;this.mutex.unlock();}\n"
    "}\n"
    "}\n"
    "function $snackbarHost(scope:any,site:string,options:any){\n"
    "const data:any=$read(scope,options.hostState.shown.s);\n"
    "$composeEffect(scope,site+':timer',[data],()=>$launchEffect(function*(){"
    "if(data!==null&&data.duration!=='Indefinite'){"
    "yield* $kDelay(data.duration==='Long'?10000:4000);data.dismiss();}}));\n"
    "if(data!==null)$material(scope,site,'snackbar',{...options,text:data.message,"
    "trailingContent:(s:any)=>{if(data.actionLabel!==null)"
    "$button(s,'action','text',{onClick:data.performAction,content:()=>data.actionLabel});"
    "if(data.withDismissAction)$button(s,'dismiss','icon',{description:'Dismiss',"
    "onClick:data.dismiss,content:()=>'×'});}});\n"
    "}\n";

/* Reads through Kotlin delegates and .value must observe the currently
 * rendering group. Restore the caller on every return and exceptional exit.
 * Deferred events run outside this stack and never subscribe a stale scope. */
static const char effect_support[] =
    "function $launchEffect(work:any){\n"
    "const job=new $KJob(null,false,true);const scope=new $KScope($kImmediate(job));\n"
    "const iterator=work(scope);let complete=false,version=0;\n"
    "const cancellation={$exception:'CancellationException',message:'Effect left "
    "composition'};\n"
    "function step(value:any,failed:boolean){\n"
    "while(!complete){\n"
    "let result:any;\n"
    "try{result=failed?iterator.throw(value):iterator.next(value);}\n"
    "catch(error:any){complete=true;job.running=false;job.fail(error);job.finish();"
    "if(error===cancellation)return;throw error;}\n"
    "if(result.done){complete=true;job.running=false;job.complete();job.finish();"
    "return;}\n"
    "const ticket=++version;let inside=true,resumed=false;\n"
    "function resume(next:any,bad:boolean){\n"
    "if(complete||version!==ticket)return;\n"
    "if(resumed)throw {$exception:'IllegalStateException',message:'Already resumed'};\n"
    "resumed=true;if(inside){value=next;failed=bad;}else step(next,bad);\n"
    "}\n"
    "try{result.value({context:scope,resume:(v:any)=>resume(v,false),"
    "resumeWithException:(e:any)=>resume(e,true)});}\n"
    "catch(e:any){inside=false;value=e;failed=true;continue;}\n"
    "inside=false;if(!resumed)return;\n"
    "}\n"
    "}\n"
    "step(undefined,false);\n"
    "return ()=>{const before=version;job.fail(cancellation);"
    "if(!complete&&before===version){version++;step(cancellation,true);}};\n"
    "}\n"
    "function $produce(scope:any,site:string,initial:any,keys:any[],build:any){\n"
    "const state=$remember(scope,site+':value',[],()=>new $KState(initial));\n"
    "$composeEffect(scope,site,keys,()=>$launchEffect(build(state)));return state;\n"
    "}\n";

static const char lifecycle_support[] =
    "import {valueService as $lifeService} from 'ziran';\n"
    "class $KLifeState {\n"
    "  name:string;\n"
    "  ordinal:number;\n"
    "  constructor(name:string,ordinal:number){this.name=name;this.ordinal=ordinal;}\n"
    "  isAtLeast(other:$KLifeState){return this.ordinal>=other.ordinal;}\n"
    "  toString(){return this.name;}\n"
    "}\n"
    "const $KLife={DESTROYED:new $KLifeState('DESTROYED',0),INITIALIZED:new "
    "$KLifeState('INITIALIZED',1),CREATED:new $KLifeState('CREATED',2),STARTED:new "
    "$KLifeState('STARTED',3),RESUMED:new $KLifeState('RESUMED',4)};\n"
    "let $lifeOwner:any=null;\n"
    "function $getLifeOwner():any {\n"
    "  if($lifeOwner!==null)return $lifeOwner;\n"
    "  const provider=$lifeService('activity-lifecycle');\n"
    "  const state=new $KStateFlow<$KLifeState>($KLife.INITIALIZED);\n"
    "  const change=(name:any)=>{\n"
    "    const next=($KLife as any)[name];\n"
    "    if(!(next instanceof $KLifeState))throw "
    "{$exception:'IllegalStateException',message:'Missing lifecycle state'};\n"
    "    if(state.value===$KLife.DESTROYED)return;\n"
    "    state.value=next;\n"
    "    if(next===$KLife.DESTROYED)$lifeOwner=null;\n"
    "  };\n"
    "  change(provider(change));\n"
    "  const lifecycle={currentStateFlow:state,get currentState(){return "
    "state.value;}};\n"
    /* A render between windows can subscribe while the provider is still
     * destroyed. That owner is terminal even when a new window arrives. */
    "  const owner={lifecycle};\n"
    "  if(state.value!==$KLife.DESTROYED)$lifeOwner=owner;\n"
    "  return owner;\n"
    "}\n"
    "function $whileActive(owner:any,minimum:$KLifeState,start:any){\n"
    "  if(minimum===$KLife.INITIALIZED||minimum===$KLife.DESTROYED)throw "
    "{$exception:'IllegalArgumentException',message:'Invalid minimum lifecycle "
    "state'};\n"
    "  let stop:any=null,closed=false;\n"
    "  const cancel=()=>{if(stop!==null){const fn=stop;stop=null;fn();}};\n"
    "  const forget=owner.lifecycle.currentStateFlow.collect((phase:$KLifeState)=>{\n"
    "    if(closed)return;\n"
    "    if(!phase.isAtLeast(minimum)){cancel();return;}\n"
    "    if(stop===null){const end=start();if(closed)end();else stop=end;}\n"
    "  });\n"
    "  return ()=>{if(!closed){closed=true;forget();cancel();}};\n"
    "}\n";

static const char flow_collect_support[] =
    "function "
    "$collectState(scope:any,site:string,flow:any,initial:any,owner:any,minimum:any,"
    "observe:any){\n"
    "  const state=$remember(scope,site+':value',[],()=>new $KState(initial));\n"
    "  $composeEffect(scope,site+':collect',[flow,owner,minimum],()=>{\n"
    "    const start=()=>{\n"
    "      let live=true;\n"
    "      const stop=flow.collect((next:any)=>{if(live)state.value=next;});\n"
    "      return ()=>{live=false;stop();};\n"
    "    };\n"
    "    return observe===null?start():observe(owner,minimum,start);\n"
    "  });\n"
    "  return state;\n"
    "}\n"
    "function "
    "$collectCurrent(scope:any,site:string,flow:any,owner:any,minimum:any,observe:any){"
    "\n"
    "  return $collectState(scope,site,flow,flow.value,owner,minimum,observe);\n"
    "}\n";

static const char activity_result_support[] =
    "class "
    "$KOpenDocument{$openDocumentContract:boolean=true;createIntent(context:$KContext,"
    "input:string[]):$KIntent{const result=new "
    "$KIntent('android.intent.action.OPEN_DOCUMENT');result.mimeTypes=input.slice();"
    "return result;}}\n"
    "const $activityService=$kService('activity-results');\n"
    "function $activityCall(request:any):any {\n"
    "  const wire=$activityService(JSON.stringify(request));\n"
    "  const reply=wire?JSON.parse(wire):null;\n"
    "  if(!reply||reply.ok!==true){\n"
    "    const name=reply&&reply.error?reply.error:'IllegalStateException';\n"
    "    throw {$exception:name,message:name};\n"
    "  }\n"
    "  return reply;\n"
    "}\n"
    "function $activityIntent(input:$KIntent):any {\n"
    "  return "
    "{action:input.action,mimeTypes:input.mimeTypes,flags:input.flags,packageName:"
    "input.packageName,component:"
    "input.component,data:input.dataString,extras:input.extras};\n"
    "}\n"
    "class $KRingtoneManager {\n"
    "  static getDefaultUri(type:number):$AndroidUri|null {\n"
    "    const raw=$activityCall({op:'defaultTone',type}).value;\n"
    "    return raw===null?null:$AndroidUri.parse(raw);\n"
    "  }\n"
    "  static isDefault(uri:$AndroidUri):boolean {\n"
    "    return $activityCall({op:'isDefaultTone',uri:uri.toString()}).value;\n"
    "  }\n"
    "  static getRingtone(context:$KContext,uri:$AndroidUri):any {\n"
    "    const title=$activityCall({op:'toneTitle',uri:uri.toString()}).value;\n"
    "    return title===null?null:{getTitle:(owner:$KContext)=>title};\n"
    "  }\n"
    "}\n";
/* Android shows its own dialogs. A choice reaches the listener on the ZX
 * thread, and leaving the dialog calls nothing, as on Android. */
static const char picker_support[] =
    "class $KPicker{constructor(public request:any,public chosen:any){}\n"
    "show(){const id=$activityCall(this.request).id;const poll=()=>{\n"
    "const reply=$activityCall({op:'poll',id});\n"
    "if(reply.pending)$kSchedule(poll,32);\n"
    "else if(reply.values!==null)this.chosen(reply.values);};\n"
    "$kSchedule(poll,32);}}\n"
    "class $KTimePickerDialog extends $KPicker{"
    "constructor(context:$KContext,listener:any,hour:number,minute:number,"
    "is24:boolean){super({op:'pickTime',hour,minute,is24},"
    "(v:number[])=>listener(null,v[0],v[1]));}}\n"
    "class $KDatePickerDialog extends $KPicker{"
    "constructor(context:$KContext,listener:any,year:number,month:number,day:number)"
    "{super({op:'pickDate',year,month,day},"
    "(v:number[])=>listener(null,v[0],v[1],v[2]));}}\n";
static const char activity_launcher_support[] =
    "function "
    "$customDocument(scope:any,site:string,contract:$KOpenDocument,callback:(value:$"
    "AndroidUri|null)=>void):{launch:(input:string[])=>void}{const "
    "context=$compositionContext(scope) as $KContext;return "
    "$resultLauncher(scope,site,callback,(input:string[])=>$activityIntent(contract."
    "createIntent(context,input)),$documentResult);}\n"
    "function $activityResult(reply:any):any {\n"
    "  const raw=reply.data;\n"
    "  const data=raw===null?null:new $KIntent(raw.action||null);\n"
    "  if(data!==null){\n"
    "    data.extras=raw.extras;\n"
    "    data.flags=raw.flags;\n"
    "    if(typeof raw.data==='string')data.data=$AndroidUri.parse(raw.data);\n"
    "  }\n"
    "  return {resultCode:reply.resultCode,data};\n"
    "}\n"
    "function $documentResult(reply:any):$AndroidUri|null {\n"
    "  return reply.resultCode===-1&&reply.data&&typeof "
    "reply.data.data==='string'?$AndroidUri.parse(reply.data.data):null;\n"
    "}\n"
    "function "
    "$resultLauncher(scope:any,site:string,callback:any,encode:any,decode:any,provider:"
    "any=null):any {\n"
    "  const state:any=$remember(scope,site,[],()=>{\n"
    "    const self:any={active:false,jobs:Object.create(null)};\n"
    "    self.launch=(input:any)=>{\n"
    "      if(!self.active)throw {$exception:'IllegalStateException',message:'Launcher "
    "is not registered'};\n"
    "      const call=provider||$activityCall;const "
    "id=call(provider?{op:'launch',permissions:input}:{op:'launch',intent:self.encode("
    "input)}).id;\n"
    "      const poll=()=>{\n"
    "        if(!self.active)return;\n"
    "        delete self.jobs[id];\n"
    "        const reply=call({op:'poll',id});\n"
    "        if(reply.pending)self.jobs[id]=$kSchedule(poll,32);\n"
    "        else self.callback(self.decode(reply));\n"
    "      };\n"
    "      self.jobs[id]=$kSchedule(poll,0);\n"
    "    };\n"
    "    return self;\n"
    "  });\n"
    "  $composeEffect(scope,site+':live',[],()=>{\n"
    "    state.active=true;\n"
    "    return ()=>{\n"
    "      state.active=false;\n"
    "      for(const key of Object.keys(state.jobs)){\n"
    "        state.jobs[key]();delete state.jobs[key];\n"
    "        (provider||$activityCall)({op:'cancel',id:Number(key)});\n"
    "      }\n"
    "      state.callback=null;state.encode=null;state.decode=null;\n"
    "    };\n"
    "  });\n"
    "  $composeEffect(scope,site+':result',[callback,encode,decode],()=>{\n"
    "    state.callback=callback;state.encode=encode;state.decode=decode;\n"
    "    return ()=>{};\n"
    "  });\n"
    "  return state;\n"
    "}\n"
    "function "
    "$openDocument(scope:any,site:string,callback:(value:$AndroidUri|null)=>void):{"
    "launch:(input:string[])=>void}{\n"
    "  return "
    "$resultLauncher(scope,site,callback,(mimeTypes:string[])=>({action:'android."
    "intent.action.OPEN_DOCUMENT',mimeTypes}),$documentResult);\n"
    "}\n"
    "function "
    "$openTree(scope:any,site:string,callback:(value:$AndroidUri|null)=>void):{launch:("
    "input:$AndroidUri|null)=>void}{\n"
    "  return "
    "$resultLauncher(scope,site,callback,(uri:$AndroidUri|null)=>({action:'android."
    "intent.action.OPEN_DOCUMENT_TREE',initialUri:uri===null?null:uri.toString()}),$"
    "documentResult);\n"
    "}\n"
    "function "
    "$createDocument(scope:any,site:string,callback:(value:$AndroidUri|null)=>void,"
    "mimeType:string):{launch:(input:string)=>void}{\n"
    "  return "
    "$resultLauncher(scope,site,callback,(title:string)=>({action:'android.intent."
    "action.CREATE_DOCUMENT',mimeType,title}),$documentResult);\n"
    "}\n"
    "function "
    "$startForResult(scope:any,site:string,callback:(value:{resultCode:number,data:$"
    "KIntent|null})=>void):{launch:(input:$KIntent)=>void}{\n"
    "  return $resultLauncher(scope,site,callback,$activityIntent,$activityResult);\n"
    "}\n";

/* Use the platform service for the actual Android permission dialog. Keep
 * the launcher stable, but deliver results to the latest committed callback. */
static const char permission_support[] =
    "import type {Permission as $Permission} from 'ziran/react/native';\n"
    "import {PermissionsAndroid as $permissions} from 'ziran/react/native';\n"
    "function $permissionLauncher(scope:any,site:string,callback:any,request:any){"
    "const entry:any=$remember(scope,site,[],()=>{const state:any={active:false};"
    "state.launch=(value:any)=>{if(!state.active)throw "
    "{$exception:'IllegalStateException',message:'Launcher is not registered'};"
    "return "
    "request(value).then((result:any)=>{if(state.active)state.callback(result);});};"
    "return state;});"
    "$composeEffect(scope,site+':register',[callback],()=>{entry.callback=callback;"
    "entry.active=true;"
    "return ()=>{entry.active=false;entry.callback=null;};});return entry;}\n"
    "function "
    "$singlePermission(scope:any,site:string,callback:(ok:boolean)=>void):{launch:("
    "input:string)=>void}{"
    "return "
    "$permissionLauncher(scope,site,callback,(input:$Permission)=>$permissions.request("
    "input).then((status:any)=>status==='granted'));}\n"
    "function "
    "$multiplePermissions(scope:any,site:string,callback:(ok:$KMap<string,boolean>)=>"
    "void):{launch:(input:string[])=>void}{"
    "return $permissionLauncher(scope,site,callback,(input:$Permission[])=>{const "
    "names=input.slice();"
    "const result=new $KMap<string,boolean>([],false);if(!names.length)return "
    "Promise.resolve(result);"
    "return $permissions.requestMultiple(names).then((status:any)=>{for(const name of "
    "names)result.put(name,status[name]==='granted');return result;});});}\n";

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
    /* Keep registration order stable across callback changes. Only publish
     * handlers when their whole composition has rendered successfully. */
    "function "
    "$backHandler(scope:any,site:string,options:{enabled?:boolean,onBack:()=>void}){"
    "const owner:any=$compositionContext(scope);"
    "const entry:any=$remember(scope,site,[],()=>({enabled:false}));"
    "$composeEffect(scope,site+':owner',[owner],()=>{const stack=owner.$backHandlers;"
    "if(!stack)throw new Error('BackHandler requires a ComponentActivity');"
    "stack.push(entry);return ()=>{const "
    "i=stack.indexOf(entry);if(i>=0)stack.splice(i,1);};});"
    "$composeEffect(scope,site+':callback',[options.enabled,options.onBack],()=>{"
    "entry.enabled=options.enabled!==false;entry.run=options.onBack;return "
    "()=>{entry.enabled=false;};});}\n"
    "let $current:any=null;"
    /* Capture leaf cells, including those reached through cached derived values.
     * Validate without subscribing so switching branches drops obsolete readers. */
    "let $tracking:any=null;"
    "function $observe(cell:any):any{const value=$read($current,cell);"
    "if($tracking!==null)$tracking.set(cell,value);return value;}\n"
    "class $KDerived {calculate:any;deps:any=null;cached:any;busy=false;"
    "constructor(calculate:any){this.calculate=calculate;}"
    "getValue(owner:any,prop:any):any{return this.value;}"
    "get value():any{if(this.busy)throw "
    "{$exception:'IllegalStateException',message:'Recursive derived state'};"
    "let valid=this.deps!==null;"
    "if(valid)for(const [cell,old] of this.deps){const "
    "now=$read(null,cell);if(now!==old&&(old===old||now===now)){valid=false;break;}}"
    "if(valid){for(const cell of this.deps.keys())$observe(cell);return this.cached;}"
    "const parent=$tracking;this.busy=true;$tracking=new Map();"
    "try{const result=this.calculate();this.deps=$tracking;this.cached=result;"
    "if(parent!==null)for(const [cell,value] of "
    "this.deps)parent.set(cell,value);return result;}"
    "finally{$tracking=parent;this.busy=false;}}}\n"
    "class $KState "
    "{s:any;constructor(v:any,cell?:any){this.s=cell===undefined?$state(v):cell;}"
    "get value():any{return $observe(this.s);}"
    "set value(v:any){$write(this.s,v);}"
    "getValue(owner:any,prop:any):any{return this.value;}"
    "setValue(owner:any,prop:any,v:any){this.value=v;}}\n"
    /* Writes use a separate counter so mutating a map does not subscribe the writer. */
    "function $mapObserver(){let version=0;const cell=$state(version);"
    "return (changed:boolean)=>{if(changed)$write(cell,++version);else "
    "$observe(cell);};}\n"
    "function $saveState(scope:any,site:string,keys:any[],init:any){"
    "const cell=$saveCell(scope,site,keys,()=>init().s);"
    "return $remember(scope,site+':delegate',[cell],()=>new $KState(null,cell));}\n";
