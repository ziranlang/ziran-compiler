/* Android packs the measurement constraint in the high two bits. The result
 * of resolveSize uses a different mask: its high byte is measured state. */
static const char android_view[] = "android.view.View";
static const char measure_spec[] = "android.view.View.MeasureSpec";

static const struct {
  const char *owner, *name;
  int arity;
} view_methods[] = {
    {measure_spec, "makeMeasureSpec", 2}, {measure_spec, "getMode", 1},
    {measure_spec, "getSize", 1},         {measure_spec, "toString", 1},
    {android_view, "getDefaultSize", 2},  {android_view, "combineMeasuredStates", 2},
    {android_view, "resolveSize", 2},     {android_view, "resolveSizeAndState", 3}};

static const char *view_member(Java *j, const char *owner, const char *member,
                               Lexer look) {
  if (!token_is(&look, "(")) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof view_methods / sizeof *view_methods; ++i) {
    if (strcmp(owner, view_methods[i].owner) || strcmp(member, view_methods[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    expect(j, "(");
    int resolve =
        !strcmp(member, "resolveSize") || !strcmp(member, "resolveSizeAndState");
    int defaults = !strcmp(member, "getDefaultSize");
    int describe = !strcmp(member, "toString");
    write_word(j, resolve    ? "($viewSize("
                  : defaults ? "$viewDefault("
                  : describe ? "$viewSpecText("
                             : "(");
    for (int n = 0; n < view_methods[i].arity; ++n) {
      if (n) {
        expect(j, ",");
        write_word(j, resolve || defaults ? "," : "|");
      }
      write_word(j, "(");
      const char *type = operation(j, 2);
      if (!integral(type)) {
        error(j, "View sizing requires int arguments");
      }
      write_word(j, ")");
      if (!describe && !strcmp(owner, measure_spec)) {
        write_word(j,
                   n || !strcmp(member, "getMode") ? "& -1073741824" : "& 1073741823");
      }
    }
    expect(j, ")");
    if (resolve) {
      j->view_size |= 1;
      write_word(j, view_methods[i].arity == 2 ? ",0) & 16777215" : ")");
    }
    if (defaults) {
      j->view_size |= 2;
    }
    if (describe) {
      j->view_size |= 4;
    }
    write_word(j, ")");
    return describe ? "string" : "int";
  }
  return NULL;
}

static void emit_view_size(Java *j) {
  if (j->view_size & 2) {
    wrap(j, 0,
         "function $viewDefault(desired:number,spec:number):number{"
         "const mode=spec & -1073741824;"
         "return mode===1073741824||mode===-2147483648?(spec & 1073741823):desired;}",
         "");
  }
  if (j->view_size & 4) {
    wrap(j, 0,
         "function $viewSpecText(spec:number):string{"
         "const mode=spec & -1073741824;"
         "const label=mode===0?'UNSPECIFIED':mode===1073741824?'EXACTLY':"
         "mode===-2147483648?'AT_MOST':'-1073741824';"
         "return 'MeasureSpec: '+label+' '+(spec & 1073741823);}",
         "");
  }
  if (j->view_size & 1) {
    wrap(j, 0,
         "function $viewSize(desired:number,spec:number,state:number):number{"
         "const mode=spec & -1073741824;const size=spec & 1073741823;"
         "const result=mode===1073741824?size:"
         "mode===-2147483648&&size<desired?(size|16777216):desired;"
         "return result|(state & -16777216);}",
         "");
  }
}
