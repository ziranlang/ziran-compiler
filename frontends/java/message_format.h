/* Message arguments can recursively select locale-aware number, date or
 * choice subformats. Choice limits use the same adjacent doubles as Math. */
static void enable_message_format(Java *j) {
  j->calendar |= 14;
  j->wrappers = j->builders = j->text_format = j->locales = j->math_calls = 1;
  j->numeric |= 3;
}

static const char *message_format_call(Java *j) {
  Lexer look;
  const char *name = sdk_call(j, "java.text.MessageFormat", &look);
  int message = name && !strcmp(name, "format");
  if (!message) {
    name = sdk_call(j, "java.text.ChoiceFormat", &look);
    if (!name || (strcmp(name, "nextDouble") && strcmp(name, "previousDouble"))) {
      return NULL;
    }
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  if (message) {
    enable_message_format(j);
    write_word(j, "$message");
    arguments(j);
    return "String";
  }
  j->math_calls = 1;
  j->numeric |= 3;
  write_word(
      j, !strcmp(name, "previousDouble")
             ? "((x:number)=>$nextJava(x,-Infinity,64))"
             : "((x:number,up:boolean=true)=>$nextJava(x,up?Infinity:-Infinity,64))");
  arguments(j);
  return "double";
}
