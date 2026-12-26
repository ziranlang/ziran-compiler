/* Android packs the measurement constraint in the high two bits. The result
 * of resolveSize uses a different mask: its high byte is measured state. */
static const char android_view[] = "android.view.View";
static const char measure_spec[] = "android.view.View.MeasureSpec";

static const struct {
  const char *owner, *name;
  int arity;
} view_methods[] = {
    {measure_spec, "makeMeasureSpec", 2}, {measure_spec, "getMode", 1},
    {measure_spec, "getSize", 1},         {android_view, "combineMeasuredStates", 2},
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
    write_word(j, resolve ? "($viewSize(" : "(");
    for (int n = 0; n < view_methods[i].arity; ++n) {
      if (n) {
        expect(j, ",");
        write_word(j, resolve ? "," : "|");
      }
      write_word(j, "(");
      const char *type = operation(j, 2);
      if (!integral(type)) {
        error(j, "View sizing requires int arguments");
      }
      write_word(j, ")");
      if (!strcmp(owner, measure_spec)) {
        write_word(j,
                   n || !strcmp(member, "getMode") ? "& -1073741824" : "& 1073741823");
      }
    }
    expect(j, ")");
    if (resolve) {
      j->view_size = 1;
      write_word(j, view_methods[i].arity == 2 ? ",0) & 16777215" : ")");
    }
    write_word(j, ")");
    return "int";
  }
  return NULL;
}

static void emit_view_size(Java *j) {
  if (j->view_size) {
    wrap(j, 0,
         "function $viewSize(desired:number,spec:number,state:number):number{"
         "const mode=spec & -1073741824;const size=spec & 1073741823;"
         "const result=mode===1073741824?size:"
         "mode===-2147483648&&size<desired?(size|16777216):desired;"
         "return result|(state & -16777216);}",
         "");
  }
}
