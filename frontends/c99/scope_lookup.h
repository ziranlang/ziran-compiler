#ifndef ZIRAN_C99_SCOPE_LOOKUP_H
#define ZIRAN_C99_SCOPE_LOOKUP_H

#include "c99.h"
#include <string.h>

static uint64_t name_hash(const char *name) {
  uint64_t hash = UINT64_C(14695981039346656037);
  for (const unsigned char *at = (const unsigned char *)name; *at; at++) {
    hash = (hash ^ *at) * UINT64_C(1099511628211);
  }
  return hash;
}

static CVar *scope_var(C99 *c, CScope *scope, const char *name) {
  if (c->measure_names) {
    c->name_lookups++;
  }
  if (scope->name_capacity) {
    uint64_t hash = name_hash(name);
    size_t at = hash & (scope->name_capacity - 1);
    for (CVar *v; (v = scope->name_slots[at]);
         at = (at + 1) & (scope->name_capacity - 1)) {
      if (c->measure_names) {
        c->name_probes++;
      }
      if (v->name_hash == hash && !strcmp(v->name, name)) {
        return v;
      }
    }
    return NULL;
  }
  for (CVar *v = scope->vars; v; v = v->next) {
    if (c->measure_names) {
      c->name_probes++;
    }
    if (!strcmp(v->name, name)) {
      return v;
    }
  }
  return NULL;
}

#endif
