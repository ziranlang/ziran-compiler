static const char *swing_layout_call(Java *j) {
  const char *owners[] = {"javax.swing.Box", "javax.swing.Spring",
                          "javax.swing.SizeRequirements", NULL};
  for (int i = 0; owners[i]; i++) {
    Lexer look;
    const char *op = sdk_call(j, owners[i], &look);
    if (!op) {
      continue;
    }
    const char *fn = NULL, *arg = NULL, *type = owners[i];
    if (i == 0 && !strncmp(op, "create", 6)) {
      fn = "$boxCreate";
      arg = format(j, "'%s'", op);
      if (!strstr(op, "Box")) {
        type = "java.awt.Component";
      }
    }
    if (i == 1) {
      fn = "new $SpringValue";
      arg = format(j, "'%s'", op);
    }
    if (i == 2) {
      if (!strcmp(op, "getTiledSizeRequirements") ||
          !strcmp(op, "getAlignedSizeRequirements")) {
        fn = "$sizes";
      } else if (!strcmp(op, "calculateTiledPositions") ||
                 !strcmp(op, "calculateAlignedPositions")) {
        fn = "$place";
        type = "void";
      }
      arg = strstr(op, "Tiled") ? "true" : "false";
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
    return type;
  }
  return NULL;
}

static const char *swing_style_cast(Java *j) {
  Lexer look = j->l;
  if (!token_take(&look, "(") || !token_take(&look, "javax") ||
      !token_take(&look, ".") || !token_take(&look, "swing") ||
      !token_take(&look, ".") || !token_take(&look, "text") ||
      !token_take(&look, ".") || !token_take(&look, "StyleContext") ||
      !token_take(&look, ".")) {
    return NULL;
  }
  int named = token_take(&look, "NamedStyle");
  if ((!named && !token_take(&look, "SmallAttributeSet")) || !token_take(&look, ")")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  enable_styles(j);
  write_word(j, "$checkedStyle(");
  operation(j, 14);
  write_word(j, named ? ",true)" : ",false)");
  return named ? "javax.swing.text.StyleContext.NamedStyle"
               : "javax.swing.text.StyleContext.SmallAttributeSet";
}
