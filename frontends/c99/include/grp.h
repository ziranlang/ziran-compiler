#ifndef ZIRAN_C99_GRP_H
#define ZIRAN_C99_GRP_H
#include <__accounts.h>

struct group {
  char *gr_name, *gr_passwd;
  gid_t gr_gid;
  char **gr_mem;
};

struct __c_gr_state {
  struct group record;
  char *members[2];
  char name[32];
  unsigned index;
};
struct __c_gr_state __c_gr;

static inline int __c_gr_lookup(struct __c_gr_state *state, unsigned gid,
                                const char *name) {
  if (name && __c_aid_number(name, 1, &gid)) {
    return ENOENT;
  }
  if (__c_aid_name(gid, 1, state->name)) {
    return ENOENT;
  }
  struct group *g = &state->record;
  g->gr_name = state->name;
  g->gr_gid = gid;
  g->gr_passwd = NULL;
  g->gr_mem = state->members;
  state->members[0] = state->name;
  state->members[1] = NULL;
  return 0;
}

static inline struct group *getgrgid(gid_t gid) {
  if (__c_gr_lookup(&__c_gr, gid, NULL)) {
    errno = ENOENT;
    return NULL;
  }
  return &__c_gr.record;
}

static inline struct group *getgrnam(const char *name) {
  if (__c_gr_lookup(&__c_gr, 0, name)) {
    errno = ENOENT;
    return NULL;
  }
  return &__c_gr.record;
}

static inline void setgrent(void) {
  __c_gr.index = 0;
}

static inline void endgrent(void) {
  setgrent();
}

static inline struct group *getgrent(void) {
  if (__c_gr.index >= __C_AID_COUNT + 61100) {
    return NULL;
  }
  return getgrgid(__c_aid_next(__c_gr.index++, 1));
}

/* The result points inside caller storage. Account for leading alignment
 * before checking capacity, and report lookup errors without changing errno. */
static inline int __c_gr_reentrant(unsigned gid, const char *name, struct group *p,
                                   char *buf, size_t n, struct group **out) {
  *out = NULL;
  size_t pad = (-(uintptr_t)buf) & (sizeof(void *) - 1);
  if (n < pad + sizeof(struct __c_gr_state)) {
    return ERANGE;
  }
  struct __c_gr_state *state = (struct __c_gr_state *)(buf + pad);
  int saved = errno;
  int error = __c_gr_lookup(state, gid, name);
  errno = saved;
  if (!error) {
    *p = state->record;
    *out = p;
  }
  return error;
}

static inline int getgrnam_r(const char *name, struct group *p, char *buf, size_t n,
                             struct group **out) {
  return __c_gr_reentrant(0, name, p, buf, n, out);
}

static inline int getgrgid_r(gid_t gid, struct group *p, char *buf, size_t n,
                             struct group **out) {
  return __c_gr_reentrant(gid, NULL, p, buf, n, out);
}

static inline int getgrouplist(const char *name, gid_t primary, gid_t *groups,
                               int *count) {
  int capacity = *count;
  *count = 1;
  if (capacity < 1) {
    return -1;
  }
  groups[0] = primary;
  return 1;
}
#endif
