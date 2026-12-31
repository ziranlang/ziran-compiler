/* Frontend-owned helpers have SDK-relative identities. A package helper may
 * also need a separate record when an earlier module owns shared globals. */
static const struct {
  const char *id, *prefix, *prior;
} library_variants[] = {
#if !defined(ZIRAN_WITHOUT_JAVA) || !defined(ZIRAN_WITHOUT_KOTLIN)
#include "../shared/jvm/library_records.h"
#endif
/* Select the layout produced with the same owner of the math globals. */
#define JS_HELPER(name) PACKAGE_ID "ziran/javascript/" name
    {JS_HELPER("operands.c"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operators.c"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operands.c"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("operators.c"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("object.c"), "number-", JS_HELPER("string-number.c")},
    {JS_HELPER("operands.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("operands.c"), "number-", JS_HELPER("string-number.c")},
    {JS_HELPER("operators.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("operators.c"), "", JS_HELPER("string-number.c")},
    {JS_HELPER("operators.c"), "operands-", JS_HELPER("operands.c")},
    {JS_HELPER("string-number.c"), "operands-", JS_HELPER("operands.c")},
    {JS_HELPER("string-number.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("json.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("console.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("regexp.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("regexp-pattern.c"), "object-", JS_HELPER("object.c")},
#undef JS_HELPER
#include "library_defaults.h"
    {NULL, NULL, NULL},
};
