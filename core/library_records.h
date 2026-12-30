/* Frontend-owned helpers have SDK-relative identities. A package helper may
 * also need a separate record when an earlier module owns shared globals. */
static const struct {
  const char *id, *prefix, *prior;
} library_variants[] = {
#if !defined(ZIRAN_WITHOUT_JAVA) || !defined(ZIRAN_WITHOUT_KOTLIN)
#include "../shared/jvm/library_records.h"
#endif
    {PACKAGE_ID "ziran/process/schedule.c", "process-", NULL},
    {PACKAGE_ID "ziran/text/utf8.c", "text-", NULL},
    {PACKAGE_ID "ziran/text/text.c", "text-", NULL},
    {PACKAGE_ID "ziran/bytes/bytes.c", "bytes-", NULL},
    {PACKAGE_ID "ziran/javascript/intl.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/temporal-state.c", "", NULL},
/* Select the layout produced with the same owner of the math globals. */
#define JS_HELPER(name) PACKAGE_ID "ziran/javascript/" name ".c"
    {JS_HELPER("operands"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operators"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operands"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("operators"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("operands"), "number-", JS_HELPER("string-number")},
    {JS_HELPER("operators"), "", JS_HELPER("string-number")},
    {JS_HELPER("operators"), "operands-", JS_HELPER("operands")},
    {JS_HELPER("string-number"), "operands-", JS_HELPER("operands")},
#undef JS_HELPER
    {NULL, NULL, NULL},
};
