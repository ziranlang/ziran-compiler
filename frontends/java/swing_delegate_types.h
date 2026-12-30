/* A component's UI class ID selects the default Metal implementation. Some
 * roles deliberately reuse the Basic delegate, including all but one text UI. */
static const char *default_ui_class(Java *j, const char *owner) {
  if (strncmp(owner, "javax.swing.J", 13)) {
    return NULL;
  }
  const char *role = owner + 13;
  if (!strcmp(role, "InternalFrame.JDesktopIcon")) {
    role = "DesktopIcon";
  } else if (!strcmp(role, "PopupMenu.Separator")) {
    role = "PopupMenuSeparator";
  } else if (!strcmp(role, "ToolBar.Separator")) {
    role = "ToolBarSeparator";
  }
  const char *metal = format(j, "javax.swing.plaf.metal.Metal%sUI", role);
  if (sdk_public_type(j, metal)) {
    return class_object(j, metal);
  }
  const char *basic = format(j, "javax.swing.plaf.basic.Basic%sUI", role);
  return sdk_public_type(j, basic) ? class_object(j, basic) : NULL;
}

static int ui_delegate_type(Java *j, const char *owner) {
  if (strncmp(owner, "javax.swing.plaf.", 17)) {
    return 0;
  }
  size_t n = strlen(owner);
  return !strcmp(owner + n - 2, "UI") && sdk_public_type(j, owner);
}

static const char *delegate_call(Java *j) {
  Lexer match;
  const char *op = sdk_call(j, "javax.swing.ToolTipManager", &match);
  if (op && !strcmp(op, "sharedInstance")) {
    while (j->l.token.start < match.token.start) {
      next(j);
    }
    j->swing = 1;
    write_word(j, "$sharedTips");
    arguments(j);
    return "javax.swing.ToolTipManager";
  }
  Lexer path = j->l;
  if (path.token.kind != TOK_NAME || lookup(j->locals, path.token.text) ||
      lookup(j->members, path.token.text)) {
    return NULL;
  }
  Name *import = lookup(j->declared_types, path.token.text);
  const char *owner = import ? import->type : NULL;
  if (!import) {
    if (!token_take(&path, "javax") || !token_take(&path, ".") ||
        !token_take(&path, "swing") || !token_take(&path, ".") ||
        !token_take(&path, "plaf") || !token_take(&path, ".") ||
        path.token.kind != TOK_NAME) {
      return NULL;
    }
    const char *package = path.token.text;
    lex_next(&path);
    if (!token_take(&path, ".") || path.token.kind != TOK_NAME) {
      return NULL;
    }
    owner = format(j, "javax.swing.plaf.%s.%s", package, path.token.text);
  }
  if (!owner || strncmp(owner, "javax.swing.plaf.", 17)) {
    return NULL;
  }
  Lexer look;
  const char *m = sdk_call(j, owner, &look);
  if (!m) {
    return NULL;
  }
  const char *fn = NULL, *arg = NULL, *result = "javax.swing.plaf.ComponentUI";
  if ((!strcmp(owner, "javax.swing.plaf.basic.BasicBorders") ||
       !strcmp(owner, "javax.swing.plaf.metal.MetalBorders")) &&
      !strncmp(m, "get", 3) && strstr(m, "Border")) {
    fn = "$makeBorder";
    arg = format(j, "'%s.%s'", owner + 17, m);
    result = "javax.swing.border.Border";
  } else if (ui_delegate_type(j, owner) && !strcmp(m, "createUI")) {
    if (!strncmp(owner + 17, "multi.", 6)) {
      fn = "$defaultUI";
    } else if (!strncmp(owner + 17, "basic.", 6) || !strncmp(owner + 17, "metal.", 6) ||
               !strncmp(owner + 17, "synth.", 6)) {
      fn = "$makeUI";
      arg = class_object(j, owner);
    }
  } else if (!strcmp(owner, "javax.swing.plaf.basic.BasicIconFactory") ||
             !strcmp(owner, "javax.swing.plaf.metal.MetalIconFactory")) {
    fn = "$plafIcon";
    arg = format(j, "'%s','%s'", owner[17] == 'm' ? "Metal" : "Basic", m);
    result = "javax.swing.Icon";
  }
  if (!fn) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->swing = 1;
  write_word(j, fn);
  argument_list(j, arg);
  return result;
}
