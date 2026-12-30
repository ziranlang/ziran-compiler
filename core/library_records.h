/* Frontend-owned helpers have SDK-relative identities. A package helper may
 * also need a separate record when an earlier module owns shared globals. */
static const struct {
  const char *id, *prefix, *prior;
} library_variants[] = {
#if !defined(ZIRAN_WITHOUT_JAVA) || !defined(ZIRAN_WITHOUT_KOTLIN)
#include "../shared/jvm/library_records.h"
#endif
    /* When operands owns the math header globals, string-number's static
     * data starts earlier than in a standalone parents build. */
    {PACKAGE_ID "ziran/javascript/string-number.c", "operands-",
     PACKAGE_ID "ziran/javascript/operands.c"},
    {NULL, NULL, NULL},
};
