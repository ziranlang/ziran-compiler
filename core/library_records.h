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
    {PACKAGE_ID "ziran/javascript/disposable.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/async-disposable.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/math.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/iterator.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/proxy.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/promise.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/collection-source.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/string-methods.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/array-methods.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/object.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/intl.c", "", NULL},
    {PACKAGE_ID "ziran/javascript/temporal-state.c", "", NULL},
/* Select the layout produced with the same owner of the math globals. */
#define JS_HELPER(name) PACKAGE_ID "ziran/javascript/" name
    {JS_HELPER("operands.c"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operators.c"), "bytes-", PACKAGE_ID "ziran/bytes/bytes.c"},
    {JS_HELPER("operands.c"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("operators.c"), "text-", PACKAGE_ID "ziran/text/utf8.c"},
    {JS_HELPER("operands.c"), "object-", JS_HELPER("object.c")},
    {JS_HELPER("operands.c"), "number-", JS_HELPER("string-number.c")},
    {JS_HELPER("operators.c"), "", JS_HELPER("string-number.c")},
    {JS_HELPER("operators.c"), "operands-", JS_HELPER("operands.c")},
    {JS_HELPER("string-number.c"), "operands-", JS_HELPER("operands.c")},
    {JS_HELPER("string-number.c"), "object-", JS_HELPER("object.c")},
#undef JS_HELPER
    {NULL, NULL, NULL},
};
