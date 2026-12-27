#ifndef ZIRAN_RESOLV_H
#define ZIRAN_RESOLV_H
#include <arpa/nameser.h>
#include <stdlib.h>

/* Bionic alternates the high bit every 30,000 draws. Sample the low
 * fifteen bits without replacement using a partial Fisher-Yates shuffle.
 * An untouched slot stores zero and represents its own index. */
struct __c_query_ids {
  unsigned remaining, high;
  uint16_t slots[32768];
};
struct __c_query_ids *__c_resolver_ids;

static inline unsigned __res_randomid(void) {
  if (!__c_resolver_ids) {
    __c_resolver_ids = calloc(1, sizeof(struct __c_query_ids));
    if (!__c_resolver_ids) {
      abort();
    }
  }
  struct __c_query_ids *ids = __c_resolver_ids;
  if (ids->remaining <= 2768) {
    ids->high ^= 32768;
    ids->remaining = 32768;
    memset(ids->slots, 0, sizeof ids->slots);
  }
  unsigned slot = arc4random_uniform(ids->remaining);
  unsigned last = --ids->remaining;
  unsigned value = ids->slots[slot] ? ids->slots[slot] - 1 : slot;
  ids->slots[slot] = ids->slots[last] ? ids->slots[last] : last + 1;
  return ids->high | value;
}

#define res_randomid __res_randomid

static inline uint16_t _getshort(const unsigned char *p) {
  return ns_get16(p);
}

static inline uint32_t _getlong(const unsigned char *p) {
  return ns_get32(p);
}

static inline void __putshort(uint16_t value, unsigned char *p) {
  ns_put16(value, p);
}

static inline void __putlong(uint32_t value, unsigned char *p) {
  ns_put32(value, p);
}

#include <__resolver_symbols.h>
#include <__resolver_encoding.h>
#include <time.h>

static inline const char *__p_time(uint32_t seconds) {
  static char result[32];
  ns_format_ttl(seconds, result, sizeof result);
  return result;
}

static inline char *__p_secstodate(unsigned long seconds) {
  time_t instant = (time_t)seconds;
  struct tm calendar;
  static char result[32];
  if (!__c_gmtime(&instant, &calendar) ||
      !strftime(result, sizeof result, "%Y%m%d%H%M%S", &calendar)) {
    return NULL;
  }
  return result;
}

/* Bionic permits empty labels. Hyphens and underscores must be inside a
 * label, and the wildcard for an owner must occupy its entire first label. */
static inline int __res_hnok(const char *host) {
  for (const char *p = host; *p; p++) {
    if (*p == '.' || isalnum((unsigned char)*p)) {
      continue;
    }
    if ((*p != '-' && *p != '_') || p == host || p[-1] == '.' || !p[1] || p[1] == '.') {
      return 0;
    }
  }
  return 1;
}

static inline int __res_ownok(const char *name) {
  if (*name == '*' && (!name[1] || name[1] == '.')) {
    name++;
  }
  return __res_hnok(name);
}

static inline int __res_dnok(const char *name) {
  while (*name) {
    if (!isgraph((unsigned char)*name++)) {
      return 0;
    }
  }
  return 1;
}

static inline int __res_mailok(const char *name) {
  if (!*name) {
    return 1;
  }
  int escaped = 0;
  while (*name) {
    unsigned char c = *name++;
    if (!isgraph(c)) {
      return 0;
    }
    if (!escaped && c == '.') {
      return __res_hnok(name);
    }
    escaped = !escaped && c == '\\';
  }
  return 0;
}

#define dn_comp __dn_comp

static inline int __dn_comp(const char *src, u_char *dst, int size, u_char **ptrs,
                            u_char **last) {
  if (size < 0) {
    return __ns_size_error();
  }
  return ns_name_compress(src, dst, size, (const u_char **)ptrs, (const u_char **)last);
}

static inline int __dn_count_labels(const char *s) {
  int count = 0, wildcard = *s == '*';
  if (!*s) {
    return 0;
  }
  while (*s) {
    if (*s++ == '.') {
      count++;
    }
  }
  if (wildcard && count) {
    count--;
  }
  return count + (s[-1] != '.');
}

static inline int __dn_skipname(const u_char *p, const u_char *end) {
  const u_char *start = p;
  return ns_name_skip(&p, end) ? -1 : (int)(p - start);
}

static inline int dn_expand(const u_char *msg, const u_char *end, const u_char *src,
                            char *dst, int size) {
  if (size < 0) {
    return __ns_size_error();
  }
  int n = ns_name_uncompress(msg, end, src, dst, size);
  if (n > 0 && *dst == '.') {
    *dst = 0;
  }
  return n;
}

#include <__resolver_questions.h>

#include <__resolver_loc.h>
#include <__resolver_print.h>
#endif
