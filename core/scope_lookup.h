#ifndef ZIRAN_SCOPE_LOOKUP_H
#define ZIRAN_SCOPE_LOOKUP_H
#include "source.h"
#include <string.h>

/* Read-only lookup is shared by binding and the embedded compiler packages.
 * Looking up a name must not pull in the driver or the other frontends. */
/* Preserve declaration order for exports, diagnostics and slot assignment.
   Only scopes large enough to benefit get a separate name index. */
static inline size_t symbol_bucket(Scope *scope, const char *name) {
  uint32_t hash = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
    hash = (hash ^ *p) * 16777619u;
  }
  return hash & (scope->bucket_count - 1);
}

static inline Symbol *scope_candidates(Scope *scope, const char *name) {
  return scope->buckets ? scope->buckets[symbol_bucket(scope, name)] : scope->symbols;
}

static inline Symbol *frontend_find(Scope *scope, const char *name, int is_type) {
  while (scope) {
    /* Instance fields retain the class receiver, private slots and generated
     * keys. Ordinary free variables bypass the constructor's locals, even
     * when the read is in an arrow or in a deferred super() initializer. */
    if (scope->field_outer && !is_type && name[0] != '#' && name[0] != '[' &&
        strcmp(name, "this") && strcmp(name, "super")) {
      scope = scope->field_outer;
      continue;
    }
    for (Symbol *s = scope_candidates(scope, name); s;
         s = scope->buckets ? s->bucket_next : s->next) {
      if (s->is_type == is_type && !strcmp(s->name, name)) {
        return s;
      }
    }
    scope = scope->parent;
  }
  return NULL;
}

#endif
