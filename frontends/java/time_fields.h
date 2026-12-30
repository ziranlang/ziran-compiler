/* Static java.time factories. Instance methods share the same field and unit
 * objects used by the SDK enum registry. */
static const char *time_field_call(Java *j) {
  static const struct {
    const char *owner, *target;
  } entries[] = {{"java.time.temporal.ValueRange", "$range"},
                 {"java.time.temporal.TemporalAdjusters", "new $DateAdjuster"},
                 {"java.time.temporal.TemporalQueries", "new $TimeQuery"},
                 {"java.time.temporal.WeekFields", "new $WeekFields"},
                 {"java.time.chrono.ChronoPeriod", "$chronoBetween"},
                 {"java.time.chrono.ChronoLocalDate", "$chronoLocal"},
                 {"java.time.chrono.ChronoLocalDateTime", "$chronoLocal"},
                 {"java.time.Month", "$timeEnumOf"},
                 {"java.time.DayOfWeek", "$timeEnumOf"},
                 {"java.time.chrono.IsoEra", "$timeEnumOf"},
                 {"java.time.chrono.MinguoEra", "$timeEnumOf"},
                 {"java.time.chrono.ThaiBuddhistEra", "$timeEnumOf"},
                 {"java.time.chrono.HijrahEra", "$timeEnumOf"}};

  for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
    Lexer look;
    const char *owner = entries[i].owner, *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    int week = i == 3 && (!strcmp(name, "ISO") || !strcmp(name, "SUNDAY_START"));
    if (!week && !token_is(&look, "(")) {
      continue;
    }
    if (i == 1 && !strcmp(name, "ofDateAdjuster")) {
      continue;
    }
    if (!week && i != 1 && i != 2 && strcmp(name, "of") && strcmp(name, "from") &&
        strcmp(name, "between")) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    if (week) {
      write_word(j, !strcmp(name, "ISO") ? "new $WeekFields($weekdays()[0],4)"
                                         : "new $WeekFields($weekdays()[6],1)");
      return owner;
    }
    write_word(j, entries[i].target);
    const char *tag = i == 1 || i == 2 ? name : i >= 5 ? strrchr(owner, '.') + 1 : NULL;
    argument_list(j, tag ? format(j, "'%s'", tag) : NULL);
    return owner;
  }
  return NULL;
}

/* ChronoField display name, base and range units, minimum, smallest and
 * largest maximum, then ChronoUnit duration seconds and nanos. Both tables
 * follow OpenJDK 21 values() order, as in the JVM enum table. */
