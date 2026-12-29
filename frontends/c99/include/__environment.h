#ifndef ZIRAN_C99_ENVIRONMENT_H
#define ZIRAN_C99_ENVIRONMENT_H
#include <string.h>

/* Two-argument main initializes this from argv[0]. Like Bionic, setprogname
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

/* A record owns a setenv copy, or remembers a borrowed assignment's
 * original key until all host entries have been imported. */
struct __c_env_entry {
  char *assignment;
  int owned;
  struct __c_env_entry *next;
};
struct __c_env_entry *__c_environment;
int __c_env_complete;
char **__c_env_vector;
char **__c_env_public;
size_t __c_env_capacity;

/* Reserve the terminating slot before committing a mutation. The address
 * of the vector variable stays valid even when the allocation moves. */
static inline int __c_env_reserve(size_t count) {
  if (count < __c_env_capacity) {
    return 0;
  }
  if (count >= (size_t)-1 / sizeof(char *) / 2) {
    errno = ENOMEM;
    return -1;
  }
  size_t capacity = 2 * (count + 1);
  char **next = realloc(__c_env_vector, capacity * sizeof(char *));
  if (!next) {
    errno = ENOMEM;
    return -1;
  }
  __c_env_vector = next;
  __c_env_capacity = capacity;
  return 0;
}

static inline int __c_env_invalid(void) {
  errno = EINVAL;
  return -1;
}

static inline int __c_env_matches(const char *entry, const char *name, size_t len) {
  return entry && !strncmp(entry, name, len) && entry[len] == '=';
}

/* Lookup always uses live text. putenv allows the caller to change both
 * the name and the value, including renaming two keys to the same name. */
static inline size_t __c_env_index(const char *name, size_t len, int append) {
  size_t i = 0;
  while (__c_env_public && __c_env_public[i]) {
    if (!append && __c_env_matches(__c_env_public[i], name, len)) {
      break;
    }
    ++i;
  }
  return i;
}

static inline struct __c_env_entry *__c_env_original(const char *name, size_t len) {
  for (struct __c_env_entry *e = __c_environment; e; e = e->next) {
    const char *key = (char *)(e + 1);
    if (!strncmp(key, name, len) && !key[len]) {
      return e;
    }
  }
  return NULL;
}

static inline void __c_env_release(char *item) {
  struct __c_env_entry **link = &__c_environment;
  while (*link) {
    struct __c_env_entry *e = *link;
    if (e->assignment == item) {
      if (e->owned) {
        free(item);
      }
      if (__c_env_complete) {
        *link = e->next;
        free(e);
      } else {
        /* Keep the original name masked even after removal. */
        e->assignment = NULL;
        e->owned = 0;
      }
      return;
    }
    link = &e->next;
  }
}

static inline int __c_env_store(const char *name, size_t len, char *item, int owned, int append) {
  size_t i = __c_env_index(name, len, append);
  char *old = __c_env_public ? __c_env_public[i] : NULL;
  if (old == item) {
    return 0;
  }
  struct __c_env_entry *e = NULL;
  if (!__c_env_complete) {
    e = __c_env_original(name, len);
    if (e && e->assignment && e->assignment != old) {
      e = NULL;
    }
  }
  int created = !e && (owned || !__c_env_complete);
  if (created) {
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
  }
  if (!old) {
    /* A caller can assign a new environ. Grow only our own allocation. */
    int external = __c_env_public != __c_env_vector;
    if (__c_env_reserve(i + 1)) {
      if (created) {
        free(e);
      }
      return -1;
    }
    if (external && i) {
      memmove(__c_env_vector, __c_env_public, i * sizeof(char *));
    }
    __c_env_public = __c_env_vector;
    __c_env_public[i + 1] = NULL;
  } else {
    __c_env_release(old);
  }
  if (created) {
    e->next = __c_environment;
    __c_environment = e;
  }
  __c_env_public[i] = item;
  if (e) {
    e->assignment = item;
    e->owned = owned;
  }
  return 0;
}

static inline int __c_env_copy(const char *name, const char *value, int append) {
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
  if (__c_env_store(name, n, item, 1, append)) {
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
  size_t i = __c_env_index(name, len, 0);
  if (__c_env_public && __c_env_public[i]) {
    return __c_env_public[i] + len + 1;
  }
  if (__c_env_complete || __c_env_original(name, len)) {
    return NULL;
  }
  char *inherited = __c_inherited_value(name);
  if (!inherited || __c_env_copy(name, inherited, 1)) {
    return NULL;
  }
  return __c_env_public[i] + len + 1;
}

static inline int setenv(const char *name, const char *value, int overwrite) {
  if (!*name || strchr(name, '=')) {
    return __c_env_invalid();
  }
  if (!overwrite && getenv(name)) {
    return 0;
  }
  return __c_env_copy(name, value, 0);
}

static inline int putenv(char *assignment) {
  char *sep = strchr(assignment, '=');
  if (!sep || sep == assignment) {
    return __c_env_invalid();
  }
  return __c_env_store(assignment, sep - assignment, assignment, 0, 0);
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
  char **out = __c_env_public;
  for (char **p = __c_env_public; *p; ++p) {
    if (__c_env_matches(*p, key, n)) {
      __c_env_release(*p);
    } else {
      *out++ = *p;
    }
  }
  *out = NULL;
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
  free(__c_env_vector);
  __c_env_vector = NULL;
  __c_env_public = NULL;
  __c_env_capacity = 0;
  __c_env_complete = 1;
  return 0;
}
#endif
