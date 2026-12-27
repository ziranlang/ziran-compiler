#ifndef ZIRAN_NL_TYPES_H
#define ZIRAN_NL_TYPES_H
#include <errno.h>

#define NL_CAT_LOCALE 1
#define NL_SETD 1
typedef void *nl_catd;
typedef int nl_item;

/* Android does not load message catalogs. Even a failed open can be passed
 * to catgets, which returns the caller's original message, without copying. */
static inline nl_catd catopen(const char *name, int flag) {
  (void)name;
  (void)flag;
  return (nl_catd)-1L;
}

static inline char *catgets(nl_catd catalog, int set, int id, const char *message) {
  (void)catalog;
  (void)set;
  (void)id;
  return (char *)message;
}

static inline int catclose(nl_catd catalog) {
  (void)catalog;
  errno = EBADF;
  return -1;
}
#endif
