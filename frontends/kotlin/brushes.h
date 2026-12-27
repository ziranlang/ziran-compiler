/* Compose brushes. Background gradients become CSS. LinearGradient runs from the
 * first corner of the box to the opposite one, which needs the measured size, so
 * its stops are returned separately and the composition runtime adds the angle. */
static int brush_symbol(Parser *p, Text n) {
  Text path = lookup(p->type_imports, n);
  return path ? !strcmp(path, "androidx.compose.ui.graphics.Brush")
              : !strcmp(n, "Brush") &&
                    has(p->wildcards, "androidx.compose.ui.graphics.");
}

static Text background_brush(Parser *p, Text *corner) {
  if (!take(p, ".")) {
    return NULL;
  }
  Text direction = NULL;
  if (take(p, "verticalGradient")) {
    direction = "to bottom";
  } else if (take(p, "horizontalGradient")) {
    direction = "to right";
  } else if (!take(p, "linearGradient")) {
    return NULL;
  }
  if (!take(p, "(")) {
    return NULL;
  }
  Parser named = *p;
  if (take(&named, "colors") && take(&named, "=")) {
    *p = named;
  }
  Text entries = expr(p, 0);
  int stops = 0;
  while (take(p, ",") && !at(p, ")")) {
    /* Explicit start, end and tile mode change the geometry. */
    Parser option = *p;
    if (letter(*option.token)) {
      next(&option);
      if (at(&option, "=")) {
        return NULL;
      }
    }
    entries = fmt(p, "%s,%s", entries, expr(p, 0));
    stops = 1;
  }
  if (!take(p, ")")) {
    return NULL;
  }
  Text list = fmt(p,
                  "(($colors:any)=>{if($colors.length<2)throw "
                  "{$exception:'IllegalArgumentException',message:'A gradient "
                  "requires at least two colors'};return "
                  "$colors.map(($v:any)=>%s).join(',');})(%s%s%s)",
                  stops ? "$materialColor($v.second)+' '+($v.first*100)+'%'"
                        : "$materialColor($v)",
                  stops ? "[" : "", entries, stops ? "]" : "");
  if (!direction) {
    if (*corner) {
      return NULL;
    }
    *corner = list;
    return "";
  }
  return fmt(p, "'linear-gradient(%s,'+%s+')'", direction, list);
}

/* CSS outlines paint over the content without taking layout space, as Compose
 * borders do. The negative offset keeps the line inside the box. */
static Text border_style(Parser *p) {
  Text values[3] = {0};
  static const Text names[] = {"width", "color", "shape"};
  for (unsigned slot = 0; !take(p, ")"); slot++) {
    Parser named = *p;
    Text key = letter(*named.token) ? next(&named) : "";
    if (take(&named, "=")) {
      *p = named;
      for (slot = 0; slot < 3 && strcmp(names[slot], key); slot++) {
      }
    }
    if (slot >= 3 || values[slot] || brush_symbol(p, p->token)) {
      return NULL;
    }
    Name *saved = p->locals;
    if (slot == 1) {
      bind_name(p, &p->locals, "$colorArgument");
    }
    Text path = lookup(p->type_imports, p->token);
    if (slot == 2 &&
        (path ? !strcmp(path, "androidx.compose.foundation.shape.CircleShape")
              : at(p, "CircleShape") &&
                    has(p->wildcards, "androidx.compose.foundation.shape."))) {
      next(p);
      values[slot] = "9999";
    } else {
      values[slot] = expr(p, 0);
    }
    p->locals = saved;
    if (!take(p, ",") && !at(p, ")")) {
      return NULL;
    }
  }
  if (!values[0] || !values[1]) {
    return NULL;
  }
  p->material_used = 1;
  return fmt(p,
             "(($w:number)=>'outline:'+$w+'px solid '+$materialColor(%s)+"
             "';outline-offset:-'+$w+'px%s)(%s)",
             values[1],
             values[2] ? fmt(p, ";border-radius:'+(%s)+'px'", values[2]) : "'",
             values[0]);
}
