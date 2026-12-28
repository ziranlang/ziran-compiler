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
  int suspend = render == SUSPEND_LAMBDA, char_items = p->char_items;
  p->char_items = 0;
  if (suspend) {
    render = 0;
  }
  Text outer_label = p->lambda_label;
  Text dot = label ? strrchr(label, '.') : NULL;
  p->lambda_label = dot ? dot + 1 : label;
  Name *outer_targets = p->return_targets;
  if (!p->lambda_label ||
      (strcmp(p->lambda_label, "also") && strcmp(p->lambda_label, "run") &&
       strcmp(p->lambda_label, "let") && strcmp(p->lambda_label, "use") &&
       strcmp(p->lambda_label, "synchronized"))) {
    p->return_targets = NULL;
  }
  bind_name(p, &p->return_targets, p->lambda_label ? p->lambda_label : "");
  Name *target = p->return_targets;
  need(p, "{");
  Name *saved = p->locals;
  Text params = "", binds = "";
  int receiver = p->layout_receiver;
  if (suspend && label &&
      (runtime_symbol(p, label, "LaunchedEffect") ||
       runtime_symbol(p, label, "produceState") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label), "async") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label), "coroutineScope") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label), "runBlocking") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label), "launch") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label), "withContext") ||
       coroutine_symbol(p, label, lookup(p->type_imports, label),
                        "withTimeoutOrNull"))) {
    params = "$jobScope:any";
    bind_name(p, &p->locals, "$coroutineReceiver");
    p->locals->access = "$jobScope";
    bind_name(p, &p->locals, "ensureActive");
    p->locals->access = "$jobScope.ensureActive";
    bind_name(p, &p->locals, "isActive");
    p->locals->access = "$jobScope.isActive";
    take(p, "->");
  } else if (render == DISPOSABLE_LAMBDA || render == CLEANUP_LAMBDA ||
             render == RESUME_LAMBDA || render == START_LAMBDA) {
    if (lambda_parameters(*p) && !take(p, "->")) {
      source_error(p->src, p->start, "effect takes no explicit parameter");
    }
    if (render == DISPOSABLE_LAMBDA || render == RESUME_LAMBDA ||
        render == START_LAMBDA) {
      bind_name(p, &p->locals,
                render == START_LAMBDA    ? "onStopOrDispose"
                : render == RESUME_LAMBDA ? "onPauseOrDispose"
                                          : "onDispose");
      p->locals->access = "$onDispose";
    }
    render = 0;
  } else if (render == CHAR_ARRAY_LAMBDA) {
    if (lambda_parameters(*p) && !take(p, "->")) {
      source_error(p->src, p->start, "apply block takes no explicit parameter");
    }
    Text receiver = fmt(p, "$chars%u", p->serial++);
    params = fmt(p, "%s:string[]", receiver);
    bind_name(p, &p->locals, "$implicitReceiver");
    p->locals->access = receiver;
    bind_name(p, &p->locals, "size");
    p->locals->access = fmt(p, "%s.length", receiver);
    p->locals->numeric = INTEGER;
    render = 0;
  } else if (render == STRING_BUILDER_LAMBDA) {
    if (lambda_parameters(*p) && !take(p, "->")) {
      source_error(p->src, p->start, "buildString block takes no explicit parameter");
    }
    params = "$builder:$StringBuilder";
    bind_name(p, &p->locals, "$implicitReceiver");
    p->locals->access = "$builder";
    bind_name(p, &p->locals, "append");
    p->locals->access = "$builder.append";
    bind_name(p, &p->locals, "length");
    p->locals->access = "$builder.length";
    p->locals->numeric = INTEGER;
    render = 0;
  } else if (render == TAP_LAMBDA || render == DRAG_LAMBDA) {
    int drag = render == DRAG_LAMBDA;
    Text point = "it", delta = NULL;
    if (lambda_parameters(*p)) {
      point = name(p);
      if (drag) {
        need(p, ",");
        delta = name(p);
      }
      need(p, "->");
    } else if (drag) {
      source_error(p->src, p->start, "horizontal drag requires change and distance");
    }
    params = drag ? "$pointerChange:any,$distance:number" : "$tapPoint:any";
    if (strcmp(point, "_")) {
      bind_name(p, &p->locals, point);
      p->locals->access = drag ? "$pointerChange" : "$tapPoint";
    }
    if (delta && strcmp(delta, "_")) {
      bind_name(p, &p->locals, delta);
      p->locals->access = "$distance";
      p->locals->numeric = SINGLE;
    }
    render = 0;
  } else if (render == DRAW_LAMBDA) {
    params = "$draw:any";
    bind_name(p, &p->locals, "$drawScope");
    bind_name(p, &p->locals, "size");
    p->locals->access = "$draw.size";
    bind_name(p, &p->locals, "center");
    p->locals->access = "({$offset:true,x:$draw.center.x,y:$draw.center.y})";
    take(p, "->");
    render = 0;
  } else if (render == NOTIFICATION_LAMBDA || render == WAKE_LOCK_LAMBDA ||
             render == MEDIA_LAMBDA || render == INTENT_LAMBDA ||
             render == EDITOR_LAMBDA) {
    static Text const editor_members[] = {
        "putInt", "putLong", "putFloat", "putBoolean", "putString", "putStringSet",
        "remove", "clear",   "commit",   "apply",      NULL};
    static Text const intent_members[] = {
        "putExtra",   "setFlags", "addFlags", "setData", "setAction",
        "setPackage", "flags",    "data",     "action",  NULL};
    static Text const player_members[] = {"setAudioAttributes",
                                          "setWakeMode",
                                          "isLooping",
                                          "isPlaying",
                                          "setDataSource",
                                          "prepareAsync",
                                          "setOnPreparedListener",
                                          "setOnErrorListener",
                                          "setOnCompletionListener",
                                          "setVolume",
                                          "start",
                                          "release",
                                          NULL};
    static Text const lock_members[] = {"setReferenceCounted", "acquire", "release",
                                        "isHeld", NULL};
    Text const *members = render == EDITOR_LAMBDA      ? editor_members
                          : render == INTENT_LAMBDA    ? intent_members
                          : render == MEDIA_LAMBDA     ? player_members
                          : render == WAKE_LOCK_LAMBDA ? lock_members
                                                       : notification_setters;
    Text type = render == EDITOR_LAMBDA      ? "$KEditor"
                : render == INTENT_LAMBDA    ? "$KIntent"
                : render == MEDIA_LAMBDA     ? "$KMediaPlayer"
                : render == WAKE_LOCK_LAMBDA ? "$KWakeLock"
                                             : "$KNotificationBuilder";
    Text receiver = fmt(p, "$android%u", p->serial++);
    params = fmt(p, "%s:%s", receiver, type);
    bind_name(p, &p->locals, "$implicitReceiver");
    p->locals->access = receiver;
    for (int i = 0; members[i]; i++) {
      bind_name(p, &p->locals, members[i]);
      p->locals->access = fmt(p, "%s.%s", receiver, members[i]);
    }
    take(p, "->");
  } else if (render > 1) {
    if (lambda_parameters(*p) && !take(p, "->")) {
      source_error(p->src, p->start, "layout content takes no explicit parameter");
    }
    params = "$layout:any";
    p->layout_receiver = render;
  } else if (render == GRANT_LAMBDA || render == GRANTS_LAMBDA) {
    Text arg = "it";
    if (lambda_parameters(*p)) {
      arg = name(p);
      need(p, "->");
    }
    bind_name(p, &p->locals, arg);
    params = fmt(p, "%s:%s", arg,
                 render == GRANT_LAMBDA ? "boolean" : "$KMap<string,boolean>");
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
            binds = fmt(p, "%sconst %s=Array.isArray(%s)?%s[%d]:%s.component%d();",
                        binds, part, arg, arg, index - 1, arg, index);
          }
        } while (take(p, ","));
        need(p, ")");
      } else {
        arg = name(p);
        if (!strcmp(arg, "_")) {
          arg = fmt(p, "$ignored%u", p->serial++);
        } else {
          bind_name(p, &p->locals, arg);
          if (!*params && label && !strcmp(label, "forEachIndexed")) {
            p->locals->numeric = INTEGER;
          }
        }
      }
      params = fmt(p, "%s%s%s:any", params, *params ? "," : "", arg);
    } while (take(p, ","));
    need(p, "->");
  }
  if (label &&
      (!strcmp(label, "ByteArray") || !strcmp(label, "ShortArray") ||
       !strcmp(label, "DoubleArray")) &&
      p->locals != saved) {
    p->locals->numeric = INTEGER;
  }
  if (char_items && p->locals != saved) {
    p->locals->declared_type = "Char";
  }
  if (p->selector_kind && p->locals != saved) {
    p->locals->numeric = p->selector_kind;
    p->selector_kind = NON_NUMERIC;
  }
  int rendering = p->rendering;
  /* Inline scope functions share the caller's composition. They take
   * ordinary arguments and capture $scope lexically. */
  /* Inline collection iteration captures the parent's render scope. */
  int inline_scope =
      render < 0 || (label && (!strcmp(label, "also") || !strcmp(label, "let") ||
                               !strcmp(label, "run")));
  if (render < 0) {
    render = 0;
  }
  p->rendering = render ? render : inline_scope ? rendering : 0;
  int outer_suspend = p->in_suspend;
  if (suspend) {
    p->in_suspend = 1;
  }
  Text body = value_statements(p);
  p->in_suspend = outer_suspend;
  if (target->access) {
    body = fmt(p,
               "const %s={};try{%s}catch($jump:any){if($jump.$returnTo===%s)return "
               "$jump.value;throw $jump;}",
               target->access, body, target->access);
  }
  p->return_targets = outer_targets;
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
  if (suspend) {
    return fmt(p, "(function*(%s%s):Generator<any,any,any>{%s%s})%s",
               p->class_label ? (*params ? "this:any," : "this:any") : "", params,
               binds, body, p->class_label ? ".bind(this)" : "");
  }
  Text fn = fmt(p, "(%s)=>{%s%s}", params, binds, body);
  carry_element(p, body, fn);
  if (collection_expression(p->map_expressions, body)) {
    return collection_result(p, &p->map_expressions, fn);
  }
  return collection_expression(p->list_expressions, body)
             ? collection_result(p, &p->list_expressions, fn)
             : fn;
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
  /* Kotlin sortedBy returns a new collection, preserves ties and sorts null first. */
  Text sort = "($items:any)=>$items.sort(($a:any,$b:any)=>{"
              "const a=$fn($a);const b=$fn($b);"
              "return a===b?0:a===null?-1:b===null?1:a<b?-1:a>b?1:0;})";
  return fmt(p,
             "(($xs:any,$fn:any)=>{const $sort=%s;"
             "%sreturn $sort($xs.slice());})(%s,%s)",
             sort,
             p->sequence_used
                 ? "if($xs instanceof $Sequence)return new "
                   "$Sequence<any>(function*(){yield* $sort($xs.toList());});"
                 : "",
             x, fn);
}
