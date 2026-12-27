#ifndef ZIRAN_C99_LIBC_FTW_H
#define ZIRAN_C99_LIBC_FTW_H
#include <fts.h>

#define FTW_F 0
#define FTW_D 1
#define FTW_DNR 2
#define FTW_DP 3
#define FTW_NS 4
#define FTW_SL 5
#define FTW_SLN 6
#define FTW_PHYS 1
#define FTW_MOUNT 2
#define FTW_DEPTH 4
#define FTW_CHDIR 8

struct FTW {
  int base, level;
};

typedef int (*__c_visit)(const char *, const struct stat *, int);
typedef int (*__c_visit64)(const char *, const struct stat64 *, int);
typedef int (*__c_inspect)(const char *, const struct stat *, int, struct FTW *);
typedef int (*__c_inspect64)(const char *, const struct stat64 *, int, struct FTW *);

typedef struct {
  __c_visit visit;
  __c_visit64 visit64;
  __c_inspect inspect;
  __c_inspect64 inspect64;
  int flags;
} __c_walk;

static inline int __c_visit_path(__c_walk *w, FTSENT *entry, int kind) {
  const char *path = entry->fts_path;
  struct stat *s = &entry->metadata;
  char *slash = strrchr(path, '/');
  struct FTW info = {slash ? (int)(slash - path) + 1 : 0, entry->fts_level};
  if (w->visit) {
    return w->visit(path, s, kind);
  }
  if (w->inspect) {
    return w->inspect(path, s, kind, &info);
  }
  struct stat64 wide;
  memcpy(&wide, s, sizeof wide);
  if (w->visit64) {
    return w->visit64(path, &wide, kind);
  }
  return w->inspect64(path, &wide, kind, &info);
}

static inline int __c_walk_start(__c_walk *w, const char *path, int limit) {
  if (limit < 1 || (w->flags & ~(FTW_PHYS | FTW_MOUNT | FTW_DEPTH | FTW_CHDIR))) {
    errno = EINVAL;
    return -1;
  }
  /* The iterator closes each directory after reading its entries, so a
   * one-descriptor budget is sufficient even for deep walks. */
  int options = w->flags & FTW_PHYS ? FTS_PHYSICAL : FTS_LOGICAL;
  if (!(w->flags & FTW_CHDIR)) {
    options |= FTS_NOCHDIR;
  }
  if (w->flags & FTW_MOUNT) {
    options |= FTS_XDEV;
  }
  char *roots[] = {(char *)path, NULL};
  FTS *tree = fts_open(roots, options, NULL);
  if (!tree) {
    return -1;
  }
  int result = 0;
  for (;;) {
    FTSENT *e = fts_read(tree);
    if (!e) {
      if (errno) {
        result = -1;
      }
      break;
    }
    int kind = FTW_F;
    switch (e->fts_info) {
    case FTS_D: {
      if (w->flags & FTW_DEPTH) {
        continue;
      }
      /* Bionic rechecks physical preorder directories from the callback
       * directory. A relative path may no longer resolve there. */
      struct stat check;
      if ((w->flags & FTW_PHYS) && lstat(e->fts_path, &check)) {
        continue;
      }
      kind = FTW_D;
      break;
    }
    case FTS_DP:
      if (!(w->flags & FTW_DEPTH)) {
        continue;
      }
      kind = FTW_DP;
      break;
    case FTS_DNR:
      kind = FTW_DNR;
      break;
    case FTS_DC:
      continue;
    case FTS_NS:
      kind = FTW_NS;
      break;
    case FTS_SL:
      kind = FTW_SL;
      break;
    case FTS_SLNONE:
      kind = FTW_SLN;
      break;
    case FTS_ERR:
      errno = e->fts_errno;
      result = -1;
      break;
    }
    if (result) {
      break;
    }
    result = __c_visit_path(w, e, kind);
    if (result) {
      break;
    }
  }
  int closed = fts_close(tree);
  return result ? result : closed;
}

static inline int ftw(const char *path, __c_visit callback, int limit) {
  __c_walk w = {0};
  w.visit = callback;
  return __c_walk_start(&w, path, limit);
}

static inline int ftw64(const char *path, __c_visit64 callback, int limit) {
  __c_walk w = {0};
  w.visit64 = callback;
  return __c_walk_start(&w, path, limit);
}

static inline int nftw(const char *path, __c_inspect callback, int limit, int flags) {
  __c_walk w = {0};
  w.inspect = callback;
  w.flags = flags;
  return __c_walk_start(&w, path, limit);
}

static inline int nftw64(const char *path, __c_inspect64 callback, int limit,
                         int flags) {
  __c_walk w = {0};
  w.inspect64 = callback;
  w.flags = flags;
  return __c_walk_start(&w, path, limit);
}
#endif
