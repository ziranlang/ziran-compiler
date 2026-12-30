/* Mutable java.util dates share java.time epoch arithmetic. Emit this adapter
 * only for java.util consumers, including nested factories and constructors. */
static const char *util_time_call(Java *j) {
  Lexer look = j->l;
  const char *target = NULL, *owner = NULL;
  if (token_take(&look, "new")) {
    if (look.token.kind != TOK_NAME) {
      return NULL;
    }
    Name *import = lookup(j->declared_types, look.token.text);
    if (import && !import->type) {
      return NULL;
    }
    owner = import ? import->type : look.token.text;
    if (!import && strcmp(owner, "java")) {
      return NULL;
    }
    lex_next(&look);
    while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
      owner = format(j, "%s.%s", owner, look.token.text);
      lex_next(&look);
    }
    if (!token_is(&look, "(")) {
      return NULL;
    }
    if (!strcmp(owner, "java.sql.Date") || !strcmp(owner, "java.sql.Time") ||
        !strcmp(owner, "java.sql.Timestamp")) {
      target = "$sqlTemporal";
    }
    if (!strcmp(owner, "java.util.Date")) {
      target = "new $UtilDate";
    }
    if (!strcmp(owner, "java.util.GregorianCalendar")) {
      target = "new $Gregorian";
    }
    if (!strcmp(owner, "java.util.SimpleTimeZone")) {
      target = "new $SimpleZone";
    }
    if (!strcmp(owner, "java.util.Calendar.Builder")) {
      target = "new $CalendarBuilder";
    }
  } else {
    static const struct {
      const char *owner, *method, *target;
    } methods[] = {{"java.util.Calendar", "getInstance", "$gregorian"},
                   {"java.sql.Date", "valueOf", "$sqlTemporal"},
                   {"java.sql.Time", "valueOf", "$sqlTemporal"},
                   {"java.sql.Timestamp", "valueOf", "$sqlTemporal"},
                   {"java.sql.Timestamp", "from", "$sqlTemporal"},
                   {"java.util.Date", "from", "$dateFrom"},
                   {"java.util.Date", "UTC", "$dateUTC"},
                   {"java.util.TimeZone", "getTimeZone", "$utilZone"},
                   {"java.util.TimeZone", "getDefault", "$defaultZone"},
                   {"java.util.TimeZone", "setDefault", "$setDefaultZone"}};

    for (size_t i = 0; i < sizeof methods / sizeof methods[0]; i++) {
      const char *name = sdk_call(j, methods[i].owner, &look);
      if (name && !strcmp(name, methods[i].method)) {
        owner = methods[i].owner;
        target = methods[i].target;
        break;
      }
    }
  }
  if (!target) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 2;
  write_word(j, target);
  if (!strcmp(target, "$sqlTemporal")) {
    j->calendar |= 16;
    argument_list(j, format(j, "'%s'", owner + 9));
  } else {
    arguments(j);
  }
  return owner;
}
