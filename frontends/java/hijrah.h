/* JDK 21 Umm al-Qura month lengths (AH 1300..1600). Each bit is the
 * excess over 29 days, least significant bit first. Reproduce with
 * tests/coverage/java/HijrahData.java. Search year starts, then at most
 * twelve months. Keep the Gregorian epoch day for chronology interop. */
static const char *hijrah_call(Java *j) {
  const char *type = "java.time.chrono.HijrahChronology";
  Lexer look;
  const char *m = sdk_member(j, type, &look), *target = NULL;
  if (m && !strcmp(m, "INSTANCE")) {
    target = "$hijrah";
  } else {
    type = "java.time.chrono.HijrahDate";
    m = sdk_call(j, type, &look);
    if (!m || (strcmp(m, "of") && strcmp(m, "from") && strcmp(m, "now"))) {
      return NULL;
    }
    target = !strcmp(m, "now") ? "$hijrah.dateNow" : "$hijrah.date";
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 64;
  write_word(j, target);
  if (token_is(&look, "(")) {
    arguments(j);
  }
  return type;
}
