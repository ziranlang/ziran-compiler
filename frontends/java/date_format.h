/* Use the existing java.util adapter for Gregorian fields and time zones. */
static const char *date_format_call(Java *j) {
  Lexer look;
  const char *owner = "java.text.DateFormat";
  const char *m = sdk_call(j, owner, &look);
  const char *target = "$dateFactory", *first = NULL;
  if (m && (!strcmp(m, "getInstance") || !strcmp(m, "getDateInstance") ||
            !strcmp(m, "getTimeInstance") || !strcmp(m, "getDateTimeInstance"))) {
    first = format(j, "'%s'", m);
  } else if ((m = sdk_call(j, "java.text.DateFormatSymbols", &look)) &&
             !strcmp(m, "getInstance")) {
    owner = "java.text.DateFormatSymbols";
    target = "new $DateSymbols";
  } else if ((m = sdk_call(j, "java.text.DateFormat.Field", &look)) &&
             !strcmp(m, "ofCalendarField")) {
    owner = "java.text.DateFormat.Field";
    target = "$calendarAttribute";
    const char *names[] = {"ERA",
                           "YEAR",
                           "MONTH",
                           "WEEK_OF_YEAR",
                           "WEEK_OF_MONTH",
                           "DAY_OF_MONTH",
                           "DAY_OF_YEAR",
                           "DAY_OF_WEEK",
                           "DAY_OF_WEEK_IN_MONTH",
                           "AM_PM",
                           "HOUR0",
                           "HOUR_OF_DAY0",
                           "MINUTE",
                           "SECOND",
                           "MILLISECOND",
                           NULL};
    const char *items = "";
    for (int i = 0; names[i]; i++) {
      Name *item = sdk_descriptor(j, format(j, "%s.%s", owner, names[i]));
      items = format(j, "%s%s%s", items, i ? "," : "", item->type);
    }
    first = format(j, "[%s]", items);
  } else {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 6;
  j->text_format = 1;
  write_word(j, target);
  argument_list(j, first);
  return owner;
}

/* Tokenize once for both formatting and parsing. Numeric positions refer to
 * DateFormat field IDs, distinct from the Gregorian calendar field IDs. */
