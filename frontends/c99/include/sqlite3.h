/* Hosted adapter builds need their installed SQLite declarations. */
#if __STDC_HOSTED__ || defined(__GNUC__) || defined(__clang__) || defined(_MSC_VER)
#include_next <sqlite3.h>
#else
#include "../../../../../modules/sqlite/ziran_sqlite.h"
#endif
