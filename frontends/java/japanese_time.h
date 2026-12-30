/* Japanese dates use Gregorian epoch days from 1873. Era starts also split
 * years, so day-of-year and year lengths use the nearest era boundary. */
static const char *japanese_call(Java *j) {
  const char *types[] = {"JapaneseChronology", "JapaneseDate", "JapaneseEra"};
  const char *eras[] = {"MEIJI", "TAISHO", "SHOWA", "HEISEI", "REIWA"};
  for (int i = 0; i < 3; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.chrono.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    const char *target = NULL;
    int call = token_is(&look, "(");
    if (!call && i == 0 && !strcmp(name, "INSTANCE")) {
      target = "$japanese";
    }
    if (!call && i == 2) {
      for (int n = 0; n < 5; n++) {
        if (!strcmp(name, eras[n])) {
          target = format(j, "$jpEras[%d]", n);
        }
      }
    }
    if (call && i == 1 &&
        (!strcmp(name, "of") || !strcmp(name, "from") || !strcmp(name, "now"))) {
      target = !strcmp(name, "now") ? "$japanese.dateNow" : "$japanese.date";
    }
    if (call && i == 2 &&
        (!strcmp(name, "of") || !strcmp(name, "valueOf") || !strcmp(name, "values"))) {
      target = "$jpEra";
    }
    if (!target) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    write_word(j, target);
    if (call) {
      argument_list(j, i == 2 ? format(j, "'%s'", name) : NULL);
    }
    return owner;
  }
  return NULL;
}
