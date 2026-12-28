#ifndef ZIRAN_C99_ENVIRON_H
#define ZIRAN_C99_ENVIRON_H
#include <stdlib.h>

/* Only programs that inspect environ need the complete process environment.
 * Put inherited entries in process order, reusing pointers returned by
 * getenv. Keys removed or renamed before enumeration remain masked. */
static inline char ***__c_environ_location(void) {
  if (__c_env_complete) {
    return &__c_env_public;
  }
  zx_value host = zxv_call1(zxv_value_service("process"),
                            zxv_record("fact", zxv_string("environment")));
  zx_value keys = zxv_keys(host);
  size_t count = (size_t)zxv_length(keys), pos = 0;
  for (size_t i = 0; i < count; ++i) {
    zx_value key = zxv_get(keys, zxv_number(i));
    char *name = zxv_utf8(key);
    if (!name) {
      errno = ENOMEM;
      return &__c_env_public;
    }
    struct __c_env_entry *e = __c_env_original(name, strlen(name));
    if (!e) {
      char *value = zxv_utf8(zxv_get(host, key));
      int failed = !value || __c_env_copy(name, value, 1);
      free(value);
      if (failed) {
        free(name);
        errno = ENOMEM;
        return &__c_env_public;
      }
      e = __c_environment;
    }
    free(name);
    if (e->assignment) {
      size_t j = pos;
      while (__c_env_public[j] != e->assignment) {
        ++j;
      }
      memmove(__c_env_public + pos + 1, __c_env_public + pos, (j - pos) * sizeof(char *));
      __c_env_public[pos++] = e->assignment;
    }
  }
  __c_env_complete = 1;
  return &__c_env_public;
}

#define environ (*__c_environ_location())
#endif
