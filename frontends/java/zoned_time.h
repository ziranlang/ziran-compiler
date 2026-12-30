/* Zone identity is separate from its normalized offset. Fixed-offset zones
 * have no transitions. Explicit transition rules calculate their own dates. */
static const char *zoned_time_call(Java *j) {
  const char *types[] = {"ZonedDateTime",
                         "ZoneId",
                         "Clock",
                         "InstantSource",
                         "zone.ZoneRules",
                         "zone.ZoneOffsetTransition",
                         "zone.ZoneOffsetTransitionRule",
                         "chrono.ChronoZonedDateTime",
                         "chrono.ChronoLocalDate",
                         "chrono.ChronoLocalDateTime",
                         "OffsetDateTime",
                         NULL};
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.%s", types[i]);
    const char *name = sdk_call(j, owner, &look);
    if (!name || (i >= 8 && strcmp(name, "timeLineOrder"))) {
      continue;
    }
    if (i == 1 && strcmp(name, "of") && strcmp(name, "from") &&
        strcmp(name, "ofOffset") && strcmp(name, "systemDefault")) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    write_word(j, "$zoneFactory");
    argument_list(j, format(j, "'%s','%s'", types[i], name));
    return owner;
  }
  return NULL;
}
