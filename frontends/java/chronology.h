/* These calendars share ISO month boundaries and epoch days. Translate years
 * only at the API boundary so leap tests and arithmetic stay Gregorian. */
static const char *chronology_call(Java *j) {
  const char *types[] = {"IsoChronology", "MinguoChronology", "ThaiBuddhistChronology",
                         "MinguoDate",    "ThaiBuddhistDate", "Chronology"};
  const char *objects[] = {"$isoChronology", "$roc", "$thai", "$roc", "$thai"};
  for (int i = 0; i < 6; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.chrono.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    if (i < 3 ? strcmp(name, "INSTANCE")
              : (!token_is(&look, "(") || (strcmp(name, "of") && strcmp(name, "from") &&
                                           (i == 5 || strcmp(name, "now"))))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    if (i == 5 && !strcmp(name, "of")) {
      j->calendar |= 64;
    }
    if (i < 3) {
      write_word(j, objects[i]);
    } else {
      write_word(
          j, i == 5 ? (!strcmp(name, "of") ? "$lookupChronology" : "$chronologyFrom")
                    : format(j, "%s.%s", objects[i],
                             !strcmp(name, "now") ? "dateNow" : "date"));
      argument_list(j, NULL);
    }
    return owner;
  }
  return NULL;
}
