/* Event instances in Android's calendar provider. Queries use the content
 * resolver, which checks READ_CALENDAR as Android does. */
static Text calendar_expression(Parser *p, Text n, Text imported) {
  static Text const instances[][2] = {
      {"CONTENT_URI",
       "$AndroidUri.parse('content://com.android.calendar/instances/when')"},
      {"BEGIN", "\"begin\""},
      {"TITLE", "\"title\""},
      {"ALL_DAY", "\"allDay\""},
      {"VISIBLE", "\"visible\""},
      {"STATUS", "\"eventStatus\""},
      {"STATUS_TENTATIVE", "0"},
      {"STATUS_CONFIRMED", "1"},
      {"STATUS_CANCELED", "2"},
  };
  if (!at(p, ".")) {
    return NULL;
  }
  if (imported && !strcmp(imported, "android.provider.CalendarContract.Instances")) {
    Parser look = *p;
    next(&look);
    for (size_t i = 0; i < sizeof instances / sizeof *instances; i++) {
      if (take(&look, instances[i][0])) {
        *p = look;
        p->android_uri = 1;
        return instances[i][1];
      }
    }
    source_error(p->src, look.start, "unsupported calendar column %s", look.token);
  }
  if (imported ? !strcmp(imported, "android.content.ContentUris")
               : !strcmp(n, "ContentUris") && has(p->wildcards, "android.content.")) {
    p->android_uri = 1;
    return "$KContentUris";
  }
  return NULL;
}
