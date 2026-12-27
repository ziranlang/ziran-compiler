#ifndef ZIRAN_C99_PWD_H
#define ZIRAN_C99_PWD_H
#include <__accounts.h>

struct passwd {
  char *pw_name, *pw_passwd;
  uid_t pw_uid;
  gid_t pw_gid;
  char *pw_gecos, *pw_dir, *pw_shell;
};

struct __c_pw_state {
  struct passwd record;
  char name[32], dir[32], shell[32];
  unsigned index;
};
struct __c_pw_state __c_pw;

static inline int __c_pw_lookup(struct __c_pw_state *state, unsigned uid,
                                const char *name) {
  if (name && __c_aid_number(name, 0, &uid)) {
    return ENOENT;
  }
  if (__c_aid_name(uid, 0, state->name)) {
    return ENOENT;
  }
  unsigned local = uid % 100000;
  strcpy(state->dir, local < 10000 || local == 65534 ? "/" : "/data");
  strcpy(state->shell, "/system/bin/sh");
  struct passwd *p = &state->record;
  p->pw_name = state->name;
  p->pw_uid = uid;
  p->pw_gid = uid;
  p->pw_dir = state->dir;
  p->pw_shell = state->shell;
  p->pw_passwd = p->pw_gecos = NULL;
  return 0;
}

static inline struct passwd *getpwuid(uid_t uid) {
  if (__c_pw_lookup(&__c_pw, uid, NULL)) {
    errno = ENOENT;
    return NULL;
  }
  return &__c_pw.record;
}

static inline struct passwd *getpwnam(const char *name) {
  if (__c_pw_lookup(&__c_pw, 0, name)) {
    errno = ENOENT;
    return NULL;
  }
  return &__c_pw.record;
}

static inline void setpwent(void) {
  __c_pw.index = 0;
}

static inline void endpwent(void) {
  setpwent();
}

static inline struct passwd *getpwent(void) {
  if (__c_pw.index >= __C_AID_COUNT + 21100) {
    return NULL;
  }
  return getpwuid(__c_aid_next(__c_pw.index++, 0));
}

/* The result points inside caller storage. Account for leading alignment
 * before checking capacity, and report lookup errors without changing errno. */
static inline int __c_pw_reentrant(unsigned uid, const char *name, struct passwd *p,
                                   char *buf, size_t n, struct passwd **out) {
  *out = NULL;
  size_t pad = (-(uintptr_t)buf) & (sizeof(void *) - 1);
  if (n < pad + sizeof(struct __c_pw_state)) {
    return ERANGE;
  }
  struct __c_pw_state *state = (struct __c_pw_state *)(buf + pad);
  int saved = errno;
  int error = __c_pw_lookup(state, uid, name);
  errno = saved;
  if (!error) {
    *p = state->record;
    *out = p;
  }
  return error;
}

static inline int getpwnam_r(const char *name, struct passwd *p, char *buf, size_t n,
                             struct passwd **out) {
  return __c_pw_reentrant(0, name, p, buf, n, out);
}

static inline int getpwuid_r(uid_t uid, struct passwd *p, char *buf, size_t n,
                             struct passwd **out) {
  return __c_pw_reentrant(uid, NULL, p, buf, n, out);
}
#endif
