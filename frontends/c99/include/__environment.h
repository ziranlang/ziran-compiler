#ifndef ZIRAN_C99_ENVIRONMENT_H
#define ZIRAN_C99_ENVIRONMENT_H
#include <string.h>

/* ZX starts a standalone C image without argv. Like Bionic, setprogname
 * retains a pointer to the basename in the caller's string. */
const char *__progname;

static inline const char *getprogname(void) {
  return __progname;
}

static inline void setprogname(const char *name) {
  __progname = name;
  for (; *name; name++) {
    if (*name == '/') {
      __progname = name + 1;
    }
  }
}

/* Host values are inherited on demand. Mutations belong to the C image
 * and are shared between translation units, never written to the host. */
static inline char *__c_inherited_value(const char *name) {
  static char *buffer;
  zx_value value = __zxv_c_environment(zxv_string(name));
  if (!zxv_is_string(value)) {
    return NULL;
  }
  size_t count = (size_t)zxv_length(value);
  if (count > ((size_t)-1 - 1) / 3) {
    return NULL;
  }
  char *next = realloc(buffer, 3 * count + 1);
  if (!next) {
    return NULL;
  }
  buffer = next;
  size_t n = 0;
  for (size_t i = 0; i < count; i++) {
    int code = (int)zxv_char_code(value, i);
    if (code >= 0xd800 && code < 0xdc00 && i + 1 < count) {
      int low = (int)zxv_char_code(value, i + 1);
      if (low >= 0xdc00 && low < 0xe000) {
        code = (code - 0xd800) * 1024 + low - 0xdc00 + 0x10000;
        i++;
      }
    }
    if (code >= 0xd800 && code < 0xe000) {
      code = 0xfffd;
    }
    n += wcrtomb(buffer + n, code, NULL);
  }
  buffer[n] = 0;
  return buffer;
}

struct __c_env_entry {
  char *assignment;
  int owned;
  struct __c_env_entry *next;
};
struct __c_env_entry *__c_environment;
int __c_environment_cleared;

static inline int __c_env_invalid(void) {
  errno = EINVAL;
  return -1;
}

static inline int __c_env_matches(const char *entry, const char *name, size_t len) {
  return entry && !strncmp(entry, name, len) && entry[len] == '=';
}

/* putenv permits the application to edit even the name in place. Match
 * the live assignment, retaining a separate record of masked host keys. */
static inline struct __c_env_entry *__c_env_find(const char *name, size_t len) {
  for (struct __c_env_entry *e = __c_environment; e; e = e->next) {
    if (__c_env_matches(e->assignment, name, len)) {
      return e;
    }
  }
  return NULL;
}

static inline int __c_env_store(const char *name, size_t len, char *item, int owned) {
  struct __c_env_entry *e = __c_env_find(name, len);
  if (!e) {
    for (e = __c_environment; e; e = e->next) {
      if (!e->assignment && !strncmp((char *)(e + 1), name, len) &&
          !((char *)(e + 1))[len]) {
        break;
      }
    }
  }
  if (!e) {
    if (len > (size_t)-1 - sizeof *e - 1) {
      errno = ENOMEM;
      return -1;
    }
    e = calloc(1, sizeof *e + len + 1);
    if (!e) {
      errno = ENOMEM;
      return -1;
    }
    memcpy(e + 1, name, len);
    e->next = __c_environment;
    __c_environment = e;
  }
  if (e->owned) {
    free(e->assignment);
  }
  e->assignment = item;
  e->owned = owned;
  return 0;
}

static inline int __c_env_copy(const char *name, const char *value) {
  size_t n = strlen(name), m = strlen(value);
  if (n > (size_t)-1 - m - 2) {
    errno = ENOMEM;
    return -1;
  }
  char *item = malloc(n + m + 2);
  if (!item) {
    errno = ENOMEM;
    return -1;
  }
  memcpy(item, name, n);
  item[n] = '=';
  memcpy(item + n + 1, value, m + 1);
  if (__c_env_store(name, n, item, 1)) {
    free(item);
    return -1;
  }
  return 0;
}

static inline char *getenv(const char *name) {
  if (!*name || strchr(name, '=')) {
    return NULL;
  }
  size_t len = strlen(name);
  struct __c_env_entry *e = __c_env_find(name, len);
  if (e) {
    return e->assignment + len + 1;
  }
  if (__c_environment_cleared) {
    return NULL;
  }
  for (e = __c_environment; e; e = e->next) {
    if (!strcmp((char *)(e + 1), name)) {
      return NULL;
    }
  }
  /* Cache a separate assignment for each inherited variable. A second
   * lookup must not overwrite storage returned by the first one. */
  char *inherited = __c_inherited_value(name);
  if (!inherited || __c_env_copy(name, inherited)) {
    return NULL;
  }
  return __c_env_find(name, len)->assignment + len + 1;
}

static inline int setenv(const char *name, const char *value, int overwrite) {
  if (!*name || strchr(name, '=')) {
    return __c_env_invalid();
  }
  if (!overwrite && getenv(name)) {
    return 0;
  }
  return __c_env_copy(name, value);
}

static inline int putenv(char *assignment) {
  char *sep = strchr(assignment, '=');
  if (!sep || sep == assignment) {
    return __c_env_invalid();
  }
  return __c_env_store(assignment, sep - assignment, assignment, 0);
}

static inline int unsetenv(const char *name) {
  if (!*name || strchr(name, '=')) {
    return __c_env_invalid();
  }
  size_t n = strlen(name);
  if (!getenv(name)) {
    return 0;
  }
  /* A variable's value can itself be the key passed to unsetenv. */
  char *key = malloc(n + 1);
  if (!key) {
    errno = ENOMEM;
    return -1;
  }
  memcpy(key, name, n + 1);
  for (struct __c_env_entry *e = __c_environment; e; e = e->next) {
    if (__c_env_matches(e->assignment, key, n)) {
      if (e->owned) {
        free(e->assignment);
      }
      e->assignment = NULL;
      e->owned = 0;
    }
  }
  free(key);
  return 0;
}

static inline int clearenv(void) {
  while (__c_environment) {
    struct __c_env_entry *entry = __c_environment;
    __c_environment = entry->next;
    if (entry->owned) {
      free(entry->assignment);
    }
    free(entry);
  }
  __c_environment_cleared = 1;
  return 0;
}
#endif
