static const char *sdk_member(Java *j, const char *owner, Lexer *look);

/* Use the same calendar, locale and number symbols as java.text. Register
 * resolver styles with the SDK enum table so reference equality is preserved. */
static void enable_time_format(Java *j) {
  j->calendar |= 38;
  j->text_format = j->locales = j->builders = 1;
}

static const char *time_format_call(Java *j) {
  const char *types[] = {"DateTimeFormatter", "DateTimeFormatterBuilder",
                         "DecimalStyle"};
  for (int i = 0; i < 3; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.format.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    int call = token_is(&look, "(");
    if (!call &&
        !(i == 0 && (!strncmp(name, "ISO_", 4) || !strcmp(name, "BASIC_ISO_DATE") ||
                     !strcmp(name, "RFC_1123_DATE_TIME"))) &&
        !(i == 2 && !strcmp(name, "STANDARD"))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_time_format(j);
    if (!call) {
      write_word(j, i == 2 ? "$standardDigits" : format(j, "$isoPrinter('%s')", name));
      return owner;
    }
    write_word(j, i == 2 ? "$decimalStyle" : i == 1 ? "$localizedPattern" : "$printer");
    argument_list(j, format(j, "'%s'", name));
    return i == 1 ? "java.lang.String" : owner;
  }
  return NULL;
}
