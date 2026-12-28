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

/* Resolve layout operations when the complete chain is understood. Leave other
 * receivers and extensions to normal Kotlin resolution. Reused dimensions are
 * bound once, even when they set both axes. */
static int foundation_member(Parser *p, Text name, Text member) {
  Text path = lookup(p->type_imports, name);
  const char prefix[] = "androidx.compose.foundation.";
  return path ? (!strncmp(path, prefix, sizeof prefix - 1) &&
                 !strcmp(path + sizeof prefix - 1, member))
              : (!strcmp(name, member) && has(p->wildcards, prefix) &&
                 !has(p->results, name));
}

enum { CANVAS_LAYOUT = -1, SPACER_LAYOUT = -2, LOCAL_MODIFIER = -3, LAZY_LAYOUT = -4 };

static int drawing_symbol(Parser *, Text, Text, Text);

#include "brushes.h"

static int modifier_end(Parser *p, int layout) {
  if (layout == LOCAL_MODIFIER) {
    return p->newline || !*p->token || at(p, ";") || at(p, "}");
  }
  return at(p, ",") || at(p, ")");
}

static Text modifier_chain(Parser *p, int layout) {
  Text pointerKeys = "", pointerFields = "";
  unsigned detectors = 0;
  Text scroll = NULL, semantics = NULL, click = NULL, toggle = NULL;
  Parser q = *p;
  Text style = NULL, scaffold_padding = NULL, corner = NULL;
  int padded = 0, sized = 0, border_box = 0, content_box = 0;
  while (take(&q, ".")) {
    Text member = next(&q);
    Text extension = lookup(q.type_imports, member);
    if ((layout == CANVAS_LAYOUT || layout == SPACER_LAYOUT) &&
        drawing_symbol(&q, member, "androidx.compose.ui.input.pointer.",
                       "pointerInput")) {
      need(&q, "(");
      if (at(&q, ")")) {
        source_error(q.src, q.start, "pointerInput requires a key");
      }
      while (!take(&q, ")")) {
        Text key = expr(&q, 0);
        pointerKeys = fmt(&q, "%s%s%s", pointerKeys, *pointerKeys ? "," : "", key);
        if (!take(&q, ",")) {
          need(&q, ")");
          break;
        }
      }
      need(&q, "{");
      Text detector = next(&q);
      const char *prefix = "androidx.compose.foundation.gestures.";
      int drag = drawing_symbol(&q, detector, prefix, "detectHorizontalDragGestures");
      if (!drag && !drawing_symbol(&q, detector, prefix, "detectTapGestures")) {
        return NULL;
      }
      unsigned bit = drag ? 2 : 1;
      if (detectors & bit) {
        return NULL;
      }
      detectors |= bit;
      Name *saved = q.locals;
      bind_name(&q, &q.locals, "size");
      q.locals->access = "$pointerSize";
      Text handler = named_lambda(&q, drag ? DRAG_LAMBDA : TAP_LAMBDA, detector);
      q.locals = saved;
      take(&q, ";");
      need(&q, "}");
      pointerFields =
          fmt(&q, "%s,%s:($pointerSize:any,$event:any)=>(%s)($event%s)", pointerFields,
              drag ? "horizontalDrag" : "tap", handler, drag ? ",$event.delta" : "");
      continue;
    }
    if (layout == SPACER_LAYOUT &&
        drawing_symbol(&q, member, "androidx.compose.ui.draw.", "drawWithCache")) {
      size_t site = q.start;
      Name *saved = q.locals, *outer = q.cache_outer, *inputs = q.cache_inputs;
      q.cache_outer = saved;
      q.cache_inputs = NULL;
      bind_name(&q, &q.locals, "onDrawBehind");
      q.locals->access = "$onDrawBehind";
      Text build = named_lambda(&q, DRAW_LAMBDA, member);
      Text keys = "$draw.size";
      for (Name *v = q.cache_inputs; v; v = v->next) {
        keys = fmt(&q, "%s,%s", keys, v->access);
      }
      q.locals = saved;
      q.cache_outer = outer;
      q.cache_inputs = inputs;
      if (!at(&q, ",") && !at(&q, ")")) {
        return NULL;
      }
      q.cached_spacer = 1;
      *p = q;
      return fmt(p,
                 "(%s)%s%s,onDraw:($draw:any)=>$group($scope,'%u:cache:%zu',null,[%s],("
                 "$cache:any)=>{const $prev=$current;$current=$cache;try{return "
                 "(%s)($draw);}finally{$current=$prev;}})($draw)",
                 style ? style : "''",
                 detectors ? fmt(p, ",pointerKeys:[%s]", pointerKeys) : "",
                 pointerFields, p->file_id, site, keys, build);
    }
    if ((layout == 2 || layout == 3 || layout == 4) &&
        drawing_symbol(&q, member, "androidx.compose.foundation.selection.",
                       "toggleable")) {
      if (click || toggle || !take(&q, "(")) {
        return NULL;
      }
      Text value = expr(&q, 0);
      if (!take(&q, ",")) {
        return NULL;
      }
      Text enabled = expr(&q, 0);
      if (!take(&q, ",")) {
        return NULL;
      }
      Text role = next(&q);
      if (!drawing_symbol(&q, role, "androidx.compose.ui.semantics.", "Role") ||
          !take(&q, ".") || !take(&q, "Checkbox")) {
        return NULL;
      }
      take(&q, ",");
      need(&q, ")");
      if (!at(&q, "{")) {
        source_error(q.src, q.start, "toggleable requires onValueChange");
      }
      Text change = named_lambda(&q, 0, member);
      toggle = fmt(
          &q,
          "(($value:boolean,$enabled:boolean,$change:(next:boolean)=>void)=>"
          "({semanticChecked:$value,activate:$enabled?()=>$change(!$value):undefined}))"
          "(%s,%s,%s)",
          value, enabled, change);
      continue;
    }
    if (foundation_member(&q, member, "clickable") &&
        (layout == 2 || layout == 3 || layout == 4)) {
      if (click || toggle) {
        return NULL;
      }
      if (take(&q, "(") && !take(&q, ")")) {
        return NULL;
      }
      if (!at(&q, "{")) {
        return NULL;
      }
      click = named_lambda(&q, CLEANUP_LAMBDA, member);
      continue;
    }
    if ((extension ? !strcmp(extension, "androidx.compose.ui.semantics.semantics")
                   : !strcmp(member, "semantics") &&
                         has(q.wildcards, "androidx.compose.ui.semantics.")) &&
        take(&q, "{")) {
      if (semantics) {
        return NULL;
      }
      Text fields = "";
      unsigned used = 0;
      while (!at(&q, "}")) {
        Text condition = NULL;
        if (take(&q, "if")) {
          need(&q, "(");
          condition = expr(&q, 0);
          need(&q, ")");
        }
        if (take(&q, "this")) {
          need(&q, ".");
        }
        Text key = next(&q), path = lookup(q.type_imports, key);
        if (!take(&q, "=")) {
          return NULL;
        }
        const char prefix[] = "androidx.compose.ui.semantics.";
        if (path) {
          if (strncmp(path, prefix, sizeof prefix - 1)) {
            return NULL;
          }
          key = path + sizeof prefix - 1;
        } else if (!has(q.wildcards, prefix)) {
          return NULL;
        }
        Text name = NULL, value = NULL;
        unsigned bit = 0;
        if (!strcmp(key, "contentDescription")) {
          name = "description";
          bit = 1;
          value = expr(&q, 0);
        } else if (!strcmp(key, "stateDescription")) {
          name = "stateDescription";
          bit = 8;
          value = expr(&q, 0);
        } else if (!strcmp(key, "selected") &&
                   (layout == 2 || layout == 3 || layout == 4)) {
          name = "semanticSelected";
          bit = 2;
          value = expr(&q, 0);
        } else if (!strcmp(key, "liveRegion")) {
          name = "liveRegion";
          bit = 4;
          if (!take(&q, "LiveRegionMode") || !take(&q, ".")) {
            return NULL;
          }
          if (take(&q, "Polite")) {
            value = "'polite'";
          } else if (take(&q, "Assertive")) {
            value = "'assertive'";
          }
        }
        if (!value || (used & bit)) {
          return NULL;
        }
        if (condition) {
          value = fmt(&q, "((%s)?(%s):undefined)", condition, value);
        }
        used |= bit;
        fields = fmt(&q, "%s,%s:%s", fields, name, value);
        take(&q, ";");
      }
      need(&q, "}");
      if (!at(&q, ".")) {
        if (corner || !modifier_end(&q, layout)) {
          return NULL;
        }
        *p = q;
        Text base = scroll ? fmt(p, "%s(%s)}", scroll, style ? style : "''")
                           : fmt(p, "(%s)", style ? style : "''");
        if (detectors) {
          return fmt(p, "%s,pointerKeys:[%s]%s%s", base, pointerKeys, pointerFields,
                     fields);
        }
        return fmt(p, "%s%s%s", base, fields,
                   click ? fmt(p, ",activate:%s", click) : "");
      }
      if (scroll || (layout != 2 && layout != 3 && layout != 4)) {
        return NULL;
      }
      semantics = fmt(&q, "(%s)%s", style ? style : "''", fields);
      style = NULL;
      continue;
    }
    if (!take(&q, "(")) {
      return NULL;
    }
    Text part = NULL;
    int edges = 0;
    /* Scaffold edges can be live bar measurements. Keep them separate from
     * fixed CSS dimensions when this list also consumes the same insets. */
    if (layout == LAZY_LAYOUT && layout_symbol(&q, member, "padding") &&
        !scaffold_padding && has(q.locals, q.token)) {
      Parser probe = q;
      Text edges = next(&probe);
      if (take(&probe, ")") && take(&probe, ".") &&
          layout_symbol(&probe, probe.token, "consumeWindowInsets")) {
        next(&probe);
        if (take(&probe, "(") && take(&probe, edges) && take(&probe, ")")) {
          q = probe;
          scaffold_padding = edges;
          continue;
        }
      }
    }
    if (layout_symbol(&q, member, "safeDrawingPadding") ||
        layout_symbol(&q, member, "imePadding")) {
      /* ZxActivity.applyContentInsets consumes the union at the scene root.
       * Older Android windows resize for the keyboard. The content viewport
       * has no remaining insets to add to the child's explicit padding. */
      if (!take(&q, ")")) {
        source_error(q.src, q.start, "%s takes no arguments", member);
      }
      continue;
    }
    if (foundation_member(&q, member, "horizontalScroll") ||
        foundation_member(&q, member, "verticalScroll")) {
      if (scroll || semantics || (layout != 2 && layout != 3)) {
        return NULL;
      }
      Parser named = q;
      if (take(&named, "state") && take(&named, "=")) {
        q = named;
      }
      Text state = expr(&q, 0);
      take(&q, ",");
      if (!take(&q, ")")) {
        return NULL;
      }
      q.scroll_used = 1;
      scroll = fmt(
          &q, "'',scroll:{outer:(%s),state:(%s).s,horizontal:%s,move:$scrollTo,inner:",
          style ? style : "''", state,
          foundation_member(&q, member, "horizontalScroll") ? "true" : "false");
      style = NULL;
      continue;
    }
    if (layout_symbol(&q, member, "fillMaxWidth") ||
        layout_symbol(&q, member, "fillMaxHeight") ||
        layout_symbol(&q, member, "fillMaxSize")) {
      int width = layout_symbol(&q, member, "fillMaxWidth"),
          height = layout_symbol(&q, member, "fillMaxHeight");
      if (at(&q, ")")) {
        part = width    ? "'width:100%'"
               : height ? "'height:100%'"
                        : "'width:100%;height:100%'";
      } else {
        Parser arg = q;
        if (take(&arg, "fraction") && take(&arg, "=")) {
          q = arg;
        }
        Text fraction = expr(&q, 0);
        Text dimensions = width    ? "'width:'+$pct"
                          : height ? "'height:'+$pct"
                                   : "'width:'+$pct+';height:'+$pct";
        part = fmt(&q,
                   "(($f:any)=>{const $pct=Math.min(1,Math.max(0,$f))*100+'%%';return "
                   "%s;})(%s)",
                   dimensions, fraction);
      }
    } else if (!strcmp(member, "matchParentSize") && q.layout_receiver == 4 &&
               at(&q, ")")) {
      part = "'position:absolute;left:0;top:0;width:100%;height:100%'";
    } else if (extension ? !strcmp(extension, "androidx.compose.foundation.background")
                         : !strcmp(member, "background") &&
                               has(q.wildcards, "androidx.compose.foundation.") &&
                               !has(q.results, member)) {
      Parser arg = q;
      if (take(&arg, "color") && take(&arg, "=")) {
        q = arg;
      }
      Text paint;
      if (brush_symbol(&q, q.token)) {
        next(&q);
        paint = background_brush(&q, &corner);
        if (!paint) {
          return NULL;
        }
      } else {
        Name *saved = q.locals;
        bind_name(&q, &q.locals, "$colorArgument");
        Text color = expr(&q, 0);
        q.locals = saved;
        paint = fmt(&q, "$materialColor(%s)", color);
      }
      int round = 0;
      if (take(&q, ",") && !at(&q, ")")) {
        if (take(&q, "shape")) {
          need(&q, "=");
        }
        Text shape = next(&q), path = lookup(q.type_imports, shape);
        if (path ? strcmp(path, "androidx.compose.foundation.shape.CircleShape")
                 : strcmp(shape, "CircleShape") ||
                       !has(q.wildcards, "androidx.compose.foundation.shape.")) {
          return NULL;
        }
        round = 1;
      }
      q.material_used = 1;
      part = *paint  ? fmt(&q, "('background:'+%s%s)", paint,
                          round ? "+';border-radius:9999px'" : "")
             : round ? "'border-radius:9999px'"
                     : "''";
    } else if (foundation_member(&q, member, "border")) {
      if (padded) {
        return NULL;
      }
      part = border_style(&q);
      if (!part) {
        return NULL;
      }
      style = style ? fmt(&q, "%s+';'+%s", style, part) : part;
      continue;
    } else if (layout_symbol(&q, member, "aspectRatio")) {
      Parser arg = q;
      if (take(&arg, "ratio") && take(&arg, "=")) {
        q = arg;
      }
      Text ratio = expr(&q, 0);
      part = fmt(&q,
                 "(($r:any)=>{if(!($r>0))throw "
                 "{$exception:'IllegalArgumentException',message:'Aspect ratio must be "
                 "positive'};return 'aspect-ratio:'+$r;})(%s)",
                 ratio);
    } else if (extension ? !strcmp(extension, "androidx.compose.ui.draw.clip")
                         : !strcmp(member, "clip") &&
                               has(q.wildcards, "androidx.compose.ui.draw.")) {
      Text path = lookup(q.type_imports, q.token);
      if (path ? !strcmp(path, "androidx.compose.foundation.shape.CircleShape")
               : at(&q, "CircleShape") &&
                     has(q.wildcards, "androidx.compose.foundation.shape.")) {
        next(&q);
        part = "'overflow:hidden;border-radius:9999px'";
      } else {
        Text radius = expr(&q, 0);
        part = fmt(&q, "'overflow:hidden;border-radius:'+ (%s)+'px'", radius);
      }
    } else if (!strcmp(member, "weight") &&
               (q.layout_receiver == 2 || q.layout_receiver == 3 ||
                q.layout_receiver == 5)) {
      Text amount = expr(&q, 0);
      part = fmt(&q,
                 "(($w:any)=>{if(!($w>0))throw "
                 "{$exception:'IllegalArgumentException',message:'Weight must be "
                 "positive'};return 'flex-grow:'+$w+';flex-basis:0px';})(%s)",
                 amount);
    } else if (layout_symbol(&q, member, "width") ||
               layout_symbol(&q, member, "height")) {
      part = fmt(&q, "'%s:'+ (%s)+'px'",
                 layout_symbol(&q, member, "width") ? "width" : "height", expr(&q, 0));
    } else if (layout_symbol(&q, member, "size")) {
      Text width = expr(&q, 0);
      if (take(&q, ",") && !at(&q, ")")) {
        part = fmt(&q, "'width:'+ (%s)+'px;height:'+ (%s)+'px'", width, expr(&q, 0));
      } else {
        part = fmt(&q, "(($s:any)=>'width:'+$s+'px;height:'+$s+'px')(%s)", width);
      }
    } else if (layout_symbol(&q, member, "padding") ||
               layout_symbol(&q, member, "widthIn") ||
               layout_symbol(&q, member, "heightIn")) {
      int padding = layout_symbol(&q, member, "padding");
      Text axis = layout_symbol(&q, member, "widthIn") ? "width" : "height";
      unsigned used = 0;
      while (!at(&q, ")")) {
        Parser arg = q;
        Text name = next(&arg), key = NULL, other = NULL;
        int named = take(&arg, "=");
        if (named) {
          q = arg;
        }
        unsigned mask = 0;
        if (!padding) {
          if (!named) {
            name = used ? "max" : "min";
          }
          if (strcmp(name, "min") && strcmp(name, "max")) {
            return NULL;
          }
          mask = !strcmp(name, "min") ? 1 : 2;
          key = fmt(&q, "%s-%s", name, axis);
        } else if (!named || !strcmp(name, "all")) {
          key = "padding";
          mask = 15;
        } else if (!strcmp(name, "vertical")) {
          key = "padding-top";
          other = "padding-bottom";
          mask = 3;
        } else if (!strcmp(name, "horizontal")) {
          key = "padding-inline-start";
          other = "padding-inline-end";
          mask = 12;
        } else if (!strcmp(name, "top")) {
          key = "padding-top";
          mask = 1;
        } else if (!strcmp(name, "bottom")) {
          key = "padding-bottom";
          mask = 2;
        } else if (!strcmp(name, "start")) {
          key = "padding-inline-start";
          mask = 4;
        } else if (!strcmp(name, "end")) {
          key = "padding-inline-end";
          mask = 8;
        } else {
          return NULL;
        }
        if (used & mask) {
          source_error(q.src, q.start, "duplicate layout dimension");
        }
        used |= mask;
        Text v = expr(&q, 0);
        Text field =
            other ? fmt(&q, "(($d:any)=>'%s:'+$d+'px;%s:'+$d+'px')(%s)", key, other, v)
                  : fmt(&q, "'%s:'+ (%s)+'px'", key, v);
        part = part ? fmt(&q, "%s+';'+%s", part, field) : field;
        if (!take(&q, ",")) {
          break;
        }
      }
      if (padding) {
        edges = (used & 12 ? 1 : 0) | (used & 3 ? 2 : 0);
      }
    }
    if (!part) {
      return NULL;
    }
    take(&q, ",");
    if (!take(&q, ")")) {
      return NULL;
    }

    /* A Compose size covers the padding that follows it. A fixed size after
     * padding measures the content instead. Filled and weighted boxes share
     * the parent's space in either order. Compare each axis on its own, then
     * require one CSS box model for the element. */
    enum { WIDE = 1, TALL = 2 };

    int axes = strstr(member, "idth") ? WIDE : strstr(member, "eight") ? TALL : 0;
    int filled = 0, fixed = 0;
    if (!strcmp(member, "weight")) {
      filled = q.layout_receiver == 2 ? TALL : WIDE;
    } else if (!strncmp(member, "fillMax", 7) || !strcmp(member, "matchParentSize")) {
      filled = axes ? axes : WIDE | TALL;
    } else if (!strcmp(member, "size") || !strcmp(member, "aspectRatio")) {
      fixed = WIDE | TALL;
    } else {
      fixed = axes;
    }
    content_box |= padded & fixed;
    if (!border_box && ((edges & (sized | filled)) || (padded & filled))) {
      border_box = 1;
      part = fmt(&q, "%s+';box-sizing:border-box'", part);
    }
    sized |= filled | fixed;
    padded |= edges;
    if (border_box && content_box) {
      return NULL;
    }
    style = style ? fmt(&q, "%s+';'+%s", style, part) : part;
  }
  /* Only containers that report their measured box can place this gradient. */
  if (!modifier_end(&q, layout) ||
      (corner && (scroll || (layout != 2 && layout != 3 && layout != 4)))) {
    return NULL;
  }
  *p = q;
  Text result = style ? fmt(p, "(%s)", style) : "''";
  if (corner) {
    result = fmt(p, "%s,cornerGradient:%s", result, corner);
  }
  if (scaffold_padding) {
    result = fmt(p, "%s,scaffoldPadding:%s", result, scaffold_padding);
  }
  if (detectors && layout == SPACER_LAYOUT) {
    return NULL;
  }
  if (detectors) {
    return fmt(p, "%s,pointerKeys:[%s]%s", result, pointerKeys, pointerFields);
  }
  if (scroll) {
    result = fmt(p, "%s%s}", scroll, result);
  }
  if (semantics) {
    result = fmt(p, "%s,afterSemantics:%s", semantics, result);
  }
  if (toggle) {
    result = fmt(p, "%s,...%s", result, toggle);
  }
  if (click) {
    result = fmt(p, "%s,activate:%s", result, click);
  }
  return result;
}

static Text layout_option(Parser *p, Text slot, int layout) {
  Parser q = *p;
  if (!letter(*q.token) || has(q.locals, q.token)) {
    return NULL;
  }
  Text owner = next(&q), path = lookup(q.type_imports, owner);
  if (!path && !strcmp(owner, "androidx")) {
    path = owner;
    while (!isupper((unsigned char)*owner) && take(&q, ".") && letter(*q.token)) {
      owner = next(&q);
      path = fmt(&q, "%s.%s", path, owner);
    }
  }
  if (!path && !lookup(q.source_types, owner) && !has(q.results, owner) &&
      !has(q.fields, owner)) {
    if (has(q.wildcards, "androidx.compose.ui.") &&
        (!strcmp(owner, "Modifier") || !strcmp(owner, "Alignment"))) {
      path = fmt(&q, "androidx.compose.ui.%s", owner);
    }
    if (has(q.wildcards, "androidx.compose.ui.layout.") &&
        !strcmp(owner, "ContentScale")) {
      path = "androidx.compose.ui.layout.ContentScale";
    }
    if (has(q.wildcards, "androidx.compose.foundation.shape.") &&
        !strcmp(owner, "RoundedCornerShape")) {
      path = "androidx.compose.foundation.shape.RoundedCornerShape";
    }
  }
  if (!strcmp(slot, "modifier") && path &&
      !strcmp(path, "androidx.compose.ui.Modifier")) {
    Text result = modifier_chain(&q, layout);
    if (result) {
      *p = q;
    }
    return result;
  }
  if (layout == LAZY_LAYOUT && !strcmp(slot, "contentPadding") &&
      layout_symbol(&q, owner, "PaddingValues") && take(&q, "(")) {
    /* A single positional value covers all four edges. With two values
     * Kotlin selects the horizontal/vertical overload. Evaluate in order. */
    Text fields = "";

    enum { HORIZONTAL = 1, VERTICAL = 2, ALL = 3 };

    unsigned used = 0;
    while (!take(&q, ")")) {
      Parser arg = q;
      Text key = next(&arg);
      int named = take(&arg, "=");
      unsigned axis = used ? VERTICAL : HORIZONTAL;
      if (named) {
        q = arg;
        if (!strcmp(key, "all")) {
          axis = ALL;
        } else if (!strcmp(key, "horizontal")) {
          axis = HORIZONTAL;
        } else if (!strcmp(key, "vertical")) {
          axis = VERTICAL;
        } else {
          return NULL;
        }
      }
      Text amount = expr(&q, 0);
      int more = take(&q, ",") && !at(&q, ")");
      if (!named && !used && !more) {
        axis = ALL;
      }
      if (used & axis) {
        source_error(q.src, q.start, "duplicate list padding dimension");
      }
      used |= axis;
      fields = fmt(&q, "%s%s:%s,", fields,
                   axis == ALL        ? "all"
                   : axis == VERTICAL ? "y"
                                      : "x",
                   amount);
      if (!more) {
        need(&q, ")");
        break;
      }
    }
    *p = q;
    return fmt(p,
               "(($d:any)=>{const x=$d.x??$d.all??0,y=$d.y??$d.all??0;"
               "return {left:x,right:x,top:y,bottom:y};})({%s})",
               fields);
  }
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
    if (unit
            ? strcmp(unit, "androidx.compose.ui.unit.dp")
            : strcmp(q.token, "dp") || !has(q.wildcards, "androidx.compose.ui.unit.")) {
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
      (path ? !strcmp(path, "androidx.compose.material3.NavigationBarItemDefaults")
            : q.material_star && !strcmp(owner, "NavigationBarItemDefaults")) &&
      !strcmp(member, "colors") && at(&q, "(")) {
    const char *keys[] = {"selectedIconColor",   "selectedTextColor",
                          "indicatorColor",      "unselectedIconColor",
                          "unselectedTextColor", "disabledIconColor",
                          "disabledTextColor"};
    Text fields = slot_args(&q, keys, 7, 0, 0, 0, 0);
    *p = q;
    return fmt(p, "{%s}", fields);
  }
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
  if (strstr(slot, "Arrangement") && layout_symbol(&q, owner, "Arrangement")) {
    if (!strcmp(member, "spacedBy") && take(&q, "(")) {
      Parser arg = q;
      if (take(&arg, "space") && take(&arg, "=")) {
        q = arg;
      }
      Text amount = expr(&q, 0);
      take(&q, ",");
      if (!take(&q, ")")) {
        return NULL;
      }
      value = amount;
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
  } else if (!strcmp(slot, "contentScale") && path &&
             !strcmp(path, "androidx.compose.ui.layout.ContentScale")) {
    value = !strcmp(member, "Crop")         ? "'crop'"
            : !strcmp(member, "Fit")        ? "'fit'"
            : !strcmp(member, "FillBounds") ? "'fill-bounds'"
                                            : NULL;
  } else if ((strstr(slot, "Alignment") || !strcmp(slot, "alignment")) && path &&
             !strcmp(path, "androidx.compose.ui.Alignment")) {
    if (!strcmp(slot, "contentAlignment") || !strcmp(slot, "alignment")) {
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
  const char *missing =
      !strcmp(names[0], "imageVector")
          ? "Icon requires imageVector and contentDescription"
      : !strcmp(names[0], "painter") ? "Image requires painter and contentDescription"
      : !strcmp(names[0], "color")   ? "missing required drawing argument"
      : !strcmp(names[0], "x") || !strcmp(names[0], "width") ? "missing coordinate"
      : !strcmp(names[0], "progress") ? "LinearProgressIndicator requires progress"
      : !strcmp(names[0], "checked") && count == 4
          ? "Checkbox requires checked and onCheckedChange"
      : !strcmp(names[0], "checked") ? "Switch requires checked and onCheckedChange"
      : !strcmp(names[0], "value") && count == 7
          ? "Slider requires value and onValueChange"
      : !strcmp(names[0], "selected")
          ? "selection requires selected, onClick and content"
      : !strcmp(names[0], "message")         ? "showSnackbar requires message"
      : !strcmp(names[0], "hostState")       ? "SnackbarHost requires hostState"
      : !strcmp(names[0], "text")            ? "Text requires text"
      : !strcmp(names[0], "modifier")        ? "layout requires modifier"
      : !strcmp(names[0], "headlineContent") ? "ListItem requires headlineContent"
      : layout                               ? "button requires onClick"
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
    if (!strcmp(names[slot], "modifier")) {
      Name *local = find_name(p->locals, p->token);
      if (local && local->declared_type &&
          !strcmp(local->declared_type, "$KModifier")) {
        Parser end = *p;
        Text name = next(&end);
        if (at(&end, ",") || at(&end, ")")) {
          *p = end;
          result = fmt(p, "%s...%s,", result, name);
          if (take(p, ",")) {
            continue;
          }
          need(p, ")");
          break;
        }
      }
    }
    Text value = (layout || !strcmp(names[slot], "modifier") ||
                  !strcmp(names[slot], "colors") || !strcmp(names[0], "painter"))
                     ? layout_option(p, names[slot], layout)
                     : NULL;
    if (!strcmp(names[slot], "valueRange")) {
      Text low = expr(p, 10);
      need(p, "..");
      Text high = expr(p, 10);
      value = fmt(p, "[%s,%s]", low, high);
    }
    if (!value) {
      Name *saved = p->locals;
      if (!strcmp(names[slot], "color") || strstr(names[slot], "Color")) {
        bind_name(p, &p->locals, "$colorArgument");
      }
      value = (slots & (1u << slot)) ? slot_value(p, layout ? layout : 1) : expr(p, 0);
      p->locals = saved;
    }
    if (!strcmp(names[0], "value") && count == 7 && slot == 1) {
      value =
          fmt(p, "(($change:any)=>($raw:any)=>$change(Math.fround(Number($raw))))(%s)",
              value);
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
  if (layout > 0) {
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
  Text options = lazy_args(p, names, sizeof names / sizeof *names, 0, 0, LAZY_LAYOUT);
  int outer = p->lazy_builder;
  p->lazy_builder = 1;
  p->rendering = 0;
  Text body = block(p);
  p->rendering = 1;
  p->lazy_builder = outer;
  p->scroll_used = 1;
  return fmt(p,
             "$column($scope,'%u:%zu',{move:$scrollTo,%s},(()=>{const "
             "$sections:any[]=[];%s return "
             "$sections;})())",
             p->file_id, site, options, body);
}
