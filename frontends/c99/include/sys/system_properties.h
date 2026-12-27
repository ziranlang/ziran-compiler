#ifndef ZIRAN_C99_SYS_SYSTEM_PROPERTIES_H
#define ZIRAN_C99_SYS_SYSTEM_PROPERTIES_H
#include <__clock_wait.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define PROP_VALUE_MAX 92
#define PROP_NAME_MAX 32
#define PROP_DIRNAME "/dev/__properties__"

/* Properties belong to the image. A prop_info remains valid for the
 * area's lifetime, including when other keys are inserted or updated. */
typedef struct prop_info prop_info;

struct prop_info {
  char *name;
  char value[PROP_VALUE_MAX];
  char *long_value;
  uint32_t serial;
  prop_info *next;
};

struct __c_prop_area {
  prop_info *first;
  uint32_t serial;
};
struct __c_prop_area *__c_props;

static inline int __system_property_area_init(void) {
  if (__c_props) {
    return -1;
  }
  __c_props = calloc(1, sizeof *__c_props);
  return __c_props ? 0 : -1;
}

static inline uint32_t __system_property_area_serial(void) {
  return __c_props ? __c_props->serial : UINT32_MAX;
}

static inline uint32_t __system_property_serial(const prop_info *pi) {
  return pi->serial;
}

/* Android traverses the property trie in order, comparing sibling
 * components by length first and by bytes second. A parent precedes its
 * descendants. Maintain that order on insertion for both enumerators. */
static inline int __c_prop_compare(const char *a, const char *b) {
  for (;;) {
    size_t n = strcspn(a, "."), m = strcspn(b, ".");
    if (n != m) {
      return n < m ? -1 : 1;
    }
    int d = memcmp(a, b, n);
    if (d) {
      return d;
    }
    if (!a[n] || !b[m]) {
      return (int)a[n] - (int)b[m];
    }
    a += n + 1;
    b += m + 1;
  }
}

static inline const prop_info *__system_property_find(const char *name) {
  if (__c_props) {
    for (prop_info *p = __c_props->first; p; p = p->next) {
      if (!strcmp(name, p->name)) {
        return p;
      }
    }
  }
  return NULL;
}

static inline int __system_property_add(const char *key, unsigned keylen,
                                        const char *value, unsigned len) {
  if (!__c_props || !keylen || keylen >= INT_MAX || len >= INT_MAX ||
      (len >= PROP_VALUE_MAX && (keylen < 3 || memcmp(key, "ro.", 3)))) {
    return -1;
  }
  prop_info *p = calloc(1, sizeof *p);
  if (!p) {
    return -1;
  }
  p->name = malloc(keylen + 1);
  if (!p->name) {
    free(p);
    return -1;
  }
  memcpy(p->name, key, keylen);
  p->name[keylen] = 0;
  prop_info **slot = &__c_props->first;
  while (*slot && __c_prop_compare((*slot)->name, p->name) < 0) {
    slot = &(*slot)->next;
  }
  if ((*slot && !strcmp((*slot)->name, p->name)) || p->name[0] == '.' ||
      p->name[keylen - 1] == '.' || strstr(p->name, "..")) {
    free(p->name);
    free(p);
    return -1;
  }
  if (len >= PROP_VALUE_MAX) {
    p->long_value = malloc(len + 1);
    if (!p->long_value) {
      free(p->name);
      free(p);
      return -1;
    }
    memcpy(p->long_value, value, len);
    p->long_value[len] = 0;
    strcpy(p->value, "Must use __system_property_read_callback() to read");
    p->serial = ((uint32_t)strlen(p->value) << 24) | (1u << 16);
  } else {
    memcpy(p->value, value, len);
    p->serial = len << 24;
  }
  p->next = *slot;
  *slot = p;
  __c_props->serial++;
  return 0;
}

static inline int __system_property_update(prop_info *pi, const char *value,
                                           unsigned len) {
  if (!__c_props || len >= PROP_VALUE_MAX || pi->long_value) {
    return -1;
  }
  memmove(pi->value, value, len);
  pi->value[len] = 0;
  pi->serial = (len << 24) | ((pi->serial + 2) & 0xffffffu);
  __c_props->serial++;
  return 0;
}

static inline int __system_property_read(const prop_info *pi, char *name, char *value) {
  if (name) {
    size_t n = strlen(pi->name);
    if (n >= PROP_NAME_MAX) {
      n = PROP_NAME_MAX - 1;
    }
    memcpy(name, pi->name, n);
    name[n] = 0;
  }
  size_t n = pi->serial >> 24;
  memcpy(value, pi->value, n + 1);
  return (int)n;
}

static inline int __system_property_get(const char *name, char *value) {
  const prop_info *p = __system_property_find(name);
  if (p) {
    return __system_property_read(p, NULL, value);
  }
  value[0] = 0;
  return 0;
}

static inline void __system_property_read_callback(
    const prop_info *pi, void (*callback)(void *, const char *, const char *, uint32_t),
    void *cookie) {
  /* A callback can update the property while it still reads this snapshot. */
  char snapshot[PROP_VALUE_MAX];
  uint32_t serial = pi->serial;
  if (!pi->long_value) {
    memcpy(snapshot, pi->value, (serial >> 24) + 1);
  }
  callback(cookie, pi->name, pi->long_value ? pi->long_value : snapshot, serial);
}

static inline const prop_info *__system_property_find_nth(unsigned n) {
  const prop_info *p = __c_props ? __c_props->first : NULL;
  while (p && n) {
    p = p->next;
    n--;
  }
  return p;
}

static inline int __system_property_foreach(void (*callback)(const prop_info *, void *),
                                            void *cookie) {
  if (!__c_props) {
    return -1;
  }
  for (prop_info *p = __c_props->first; p; p = p->next) {
    callback(p, cookie);
  }
  return 0;
}

static inline bool __system_property_wait(const prop_info *pi, uint32_t old,
                                          uint32_t *out,
                                          const struct timespec *timeout) {
  if (!__c_props) {
    return false;
  }
  struct timespec left = {0, 0};
  if (timeout) {
    if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 ||
        timeout->tv_nsec >= 1000000000L) {
      return false;
    }
    left = *timeout;
  }
  for (;;) {
    uint32_t now = pi ? pi->serial : __c_props->serial;
    if (old != now) {
      *out = now;
      return true;
    }
    if (timeout && !left.tv_sec && !left.tv_nsec) {
      return false;
    }
    struct timespec pause = {0, 10000000};
    if (timeout && !left.tv_sec && left.tv_nsec < pause.tv_nsec) {
      pause = left;
    }
    int error = clock_nanosleep(CLOCK_MONOTONIC, 0, &pause, NULL);
    if (error) {
      return false;
    }
    if (timeout) {
      left.tv_nsec -= pause.tv_nsec;
      if (left.tv_nsec < 0) {
        left.tv_nsec += 1000000000L;
        left.tv_sec--;
      }
    }
  }
}

static inline uint32_t __system_property_wait_any(uint32_t old) {
  uint32_t result = UINT32_MAX;
  __system_property_wait(NULL, old, &result, NULL);
  return result;
}
#endif
