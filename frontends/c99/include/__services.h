#ifndef ZIRAN_C99_SERVICES_H
#define ZIRAN_C99_SERVICES_H
#include <__service_table.h>

struct servent {
  char *s_name, **s_aliases;
  int s_port;
  char *s_proto;
};

struct __c_service_state {
  struct servent record;
  unsigned cursor;
  char name[32], protocol[4], text[48], *aliases[4];
};
struct __c_service_state __c_servent;

/* The first matching protocol wins when the caller omits it. Bionic
 * reports aliases in the record but only looks up primary names. */
static inline const struct __c_service *__c_find_service(const char *name, int port,
                                                         const char *protocol) {
  for (size_t i = 0; i < __C_SERVICE_COUNT; i++) {
    const struct __c_service *s = __c_services + i;
    if (name ? strcmp(name, s->name) != 0 : port != htons(s->port)) {
      continue;
    }
    if (!protocol || !strcmp(protocol, s->protocol)) {
      return s;
    }
  }
  return NULL;
}

static inline struct servent *__c_service_result(const struct __c_service *s) {
  if (!s) {
    return NULL;
  }
  struct __c_service_state *state = &__c_servent;
  struct servent *r = &state->record;
  r->s_name = strcpy(state->name, s->name);
  r->s_proto = strcpy(state->protocol, s->protocol);
  r->s_port = htons(s->port);
  r->s_aliases = state->aliases;
  char *p = strcpy(state->text, s->aliases);
  unsigned count = 0;
  while (*p) {
    state->aliases[count++] = p;
    while (*p && *p != ' ') {
      p++;
    }
    if (*p) {
      *p++ = 0;
    }
  }
  state->aliases[count] = NULL;
  return r;
}

static inline struct servent *getservbyname(const char *name, const char *protocol) {
  return __c_service_result(__c_find_service(name, -1, protocol));
}

static inline struct servent *getservbyport(int port, const char *protocol) {
  return __c_service_result(__c_find_service(NULL, port, protocol));
}

static inline void setservent(int stay_open) {
  /* The built-in table has no file descriptor to keep open. */
  (void)stay_open;
  __c_servent.cursor = 0;
}

static inline void endservent(void) {
  setservent(0);
}

static inline struct servent *getservent(void) {
  if (__c_servent.cursor >= __C_SERVICE_COUNT) {
    return NULL;
  }
  return __c_service_result(__c_services + __c_servent.cursor++);
}
#endif
