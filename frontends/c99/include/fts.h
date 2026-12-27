#ifndef ZIRAN_C99_LIBC_FTS_H
#define ZIRAN_C99_LIBC_FTS_H
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define FTS_COMFOLLOW 1
#define FTS_LOGICAL 2
#define FTS_NOCHDIR 4
#define FTS_NOSTAT 8
#define FTS_PHYSICAL 16
#define FTS_SEEDOT 32
#define FTS_XDEV 64
#define FTS_OPTIONMASK 255
#define FTS_NAMEONLY 4096
#define FTS_ROOTPARENTLEVEL (-1)
#define FTS_ROOTLEVEL 0
#define FTS_MAXLEVEL 32767
#define FTS_D 1
#define FTS_DC 2
#define FTS_DEFAULT 3
#define FTS_DNR 4
#define FTS_DOT 5
#define FTS_DP 6
#define FTS_ERR 7
#define FTS_F 8
#define FTS_INIT 9
#define FTS_NS 10
#define FTS_NSOK 11
#define FTS_SL 12
#define FTS_SLNONE 13
#define FTS_AGAIN 1
#define FTS_FOLLOW 2
#define FTS_NOINSTR 3
#define FTS_SKIP 4

typedef struct _ftsent {
  struct _ftsent *fts_cycle, *fts_parent, *fts_link;
  long fts_number;
  void *fts_pointer;
  char *fts_accpath, *fts_path;
  int fts_errno, fts_symfd;
  size_t fts_pathlen, fts_namelen;
  unsigned long fts_ino, fts_dev, fts_nlink;
  short fts_level;
  unsigned short fts_info, fts_flags, fts_instr;
  struct stat *fts_statp;
  char *fts_name;
  struct stat metadata;
} FTSENT;

typedef int (*__c_fts_compare)(const FTSENT **, const FTSENT **);

typedef struct {
  FTSENT *fts_cur, *fts_child;
  int fts_options;
  __c_fts_compare fts_compar;
  FTSENT root;
  char *origin;
  int started, names_only;
} FTS;

static inline void __c_fts_free(FTSENT *head) {
  while (head) {
    FTSENT *next = head->fts_link;
    free(head->fts_path);
    free(head);
    head = next;
  }
}

static inline void __c_fts_stat(FTS *t, FTSENT *e, int follow) {
  struct stat *s = &e->metadata;
  e->fts_cycle = NULL;
  e->fts_errno = 0;
  e->fts_statp = t->fts_options & FTS_NOSTAT ? NULL : s;
  if (lstat(e->fts_accpath, s)) {
    e->fts_errno = errno;
    e->fts_info = FTS_NS;
    return;
  }
  if (S_ISLNK(s->st_mode) && follow && stat(e->fts_accpath, s)) {
    e->fts_info = FTS_SLNONE;
    return;
  }
  e->fts_ino = s->st_ino;
  e->fts_nlink = s->st_nlink;
  if (S_ISDIR(s->st_mode)) {
    if (e->fts_level && (!strcmp(e->fts_name, ".") || !strcmp(e->fts_name, ".."))) {
      e->fts_info = FTS_DOT;
      return;
    }
    for (FTSENT *p = e->fts_parent; p && p->fts_level >= 0; p = p->fts_parent) {
      if (p->fts_ino == e->fts_ino) {
        e->fts_cycle = p;
        e->fts_info = FTS_DC;
        return;
      }
    }
    e->fts_info = FTS_D;
  } else if (t->fts_options & FTS_NOSTAT) {
    e->fts_info = FTS_NSOK;
  } else if (S_ISLNK(s->st_mode)) {
    e->fts_info = FTS_SL;
  } else {
    e->fts_info = S_ISREG(s->st_mode) ? FTS_F : FTS_DEFAULT;
  }
}

static inline int __c_fts_add(FTS *t, FTSENT *parent, const char *name,
                              int names_only) {
  size_t n = strlen(name), prefix = parent->fts_pathlen;
  int slash = prefix && parent->fts_path[prefix - 1] != '/';
  if (n >= FILENAME_MAX || prefix + n + slash >= FILENAME_MAX) {
    errno = ENAMETOOLONG;
    return -1;
  }
  FTSENT *e = calloc(1, sizeof *e);
  if (!e) {
    errno = ENOMEM;
    return -1;
  }
  char *path = malloc(prefix + slash + n + 1);
  if (!path) {
    free(e);
    errno = ENOMEM;
    return -1;
  }
  if (prefix) {
    memcpy(path, parent->fts_path, prefix);
  }
  if (slash) {
    path[prefix++] = '/';
  }
  strcpy(path + prefix, name);
  e->fts_parent = parent;
  e->fts_level = parent->fts_level + 1;
  e->fts_path = path;
  e->fts_pathlen = prefix + n;
  char *last = strrchr(path, '/');
  e->fts_name = last && last[1] ? last + 1 : path;
  e->fts_namelen = strlen(e->fts_name);
  e->fts_accpath = t->origin && e->fts_level ? e->fts_name : path;
  e->fts_instr = FTS_NOINSTR;
  if (names_only) {
    e->fts_info = FTS_NSOK;
  } else {
    __c_fts_stat(t, e,
                 (t->fts_options & FTS_LOGICAL) ||
                     (!e->fts_level && (t->fts_options & FTS_COMFOLLOW)));
  }
  FTSENT **slot = &t->fts_child;
  while (*slot) {
    if (t->fts_compar) {
      const FTSENT *a = *slot, *b = e;
      if (t->fts_compar(&a, &b) > 0) {
        break;
      }
    }
    slot = &(*slot)->fts_link;
  }
  e->fts_link = *slot;
  *slot = e;
  return 0;
}

static inline FTS *fts_open(char *const *paths, int options, __c_fts_compare compare) {
  if (!paths || !*paths || (options & ~FTS_OPTIONMASK)) {
    errno = EINVAL;
    return NULL;
  }
  FTS *t = calloc(1, sizeof *t);
  if (!t) {
    errno = ENOMEM;
    return NULL;
  }
  if (options & FTS_LOGICAL) {
    options |= FTS_NOCHDIR;
  }
  t->fts_options = options;
  t->fts_compar = compare;
  t->root.fts_level = FTS_ROOTPARENTLEVEL;
  t->root.fts_info = FTS_INIT;
  if (!(options & FTS_NOCHDIR)) {
    t->origin = getcwd(NULL, 0);
    if (!t->origin) {
      free(t);
      return NULL;
    }
  }
  for (; *paths; paths++) {
    if (__c_fts_add(t, &t->root, *paths, 0)) {
      __c_fts_free(t->fts_child);
      free(t->origin);
      free(t);
      return NULL;
    }
  }
  return t;
}

/* With directory changes enabled, each access path is relative to its
 * parent. Return to the captured origin before resolving the next parent. */
static inline int __c_fts_enter(FTS *t, FTSENT *parent) {
  if (!t->origin) {
    return 0;
  }
  if (chdir(t->origin)) {
    return -1;
  }
  return parent && parent->fts_level >= 0 ? chdir(parent->fts_path) : 0;
}

static inline FTSENT *fts_children(FTS *t, int mode) {
  if (mode && mode != FTS_NAMEONLY) {
    errno = EINVAL;
    return NULL;
  }
  errno = 0;
  if (!t->started) {
    return t->fts_child;
  }
  FTSENT *e = t->fts_cur;
  if (!e || e->fts_info != FTS_D) {
    return NULL;
  }
  __c_fts_free(t->fts_child);
  t->fts_child = NULL;
  t->names_only = mode;
  DIR *dir = opendir(e->fts_accpath);
  if (!dir) {
    return NULL;
  }
  int error = 0;
  if (__c_fts_enter(t, e)) {
    error = errno;
  }
  for (struct dirent *item = readdir(dir); item && !error; item = readdir(dir)) {
    const char *name = item->d_name;
    if (!(t->fts_options & FTS_SEEDOT) && (!strcmp(name, ".") || !strcmp(name, ".."))) {
      continue;
    }
    if (__c_fts_add(t, e, name, mode)) {
      error = errno;
    }
  }
  closedir(dir);
  if (__c_fts_enter(t, e->fts_parent)) {
    error = errno;
  }
  if (error) {
    __c_fts_free(t->fts_child);
    t->fts_child = NULL;
  }
  errno = error;
  return t->fts_child;
}

static inline int fts_set(FTS *t, FTSENT *entry, int instruction) {
  (void)t;
  if (instruction < 0 || instruction > FTS_SKIP) {
    errno = EINVAL;
    return 1;
  }
  entry->fts_instr = instruction;
  return 0;
}

/* An active entry owns its unvisited siblings. Its parent stays alive until
 * the postorder visit, keeping caller state and cycle pointers valid. */
static inline FTSENT *__c_fts_next(FTS *t, FTSENT *e, FTSENT *parent) {
  while (e && e->fts_instr == FTS_SKIP) {
    FTSENT *next = e->fts_link;
    e->fts_link = NULL;
    __c_fts_free(e);
    e = next;
  }
  if (!e) {
    if (parent == &t->root) {
      t->fts_cur = NULL;
      if (!__c_fts_enter(t, NULL)) {
        errno = 0;
      }
      return NULL;
    }
    e = parent;
    e->fts_info = FTS_DP;
  }
  t->fts_cur = e;
  if (__c_fts_enter(t, e->fts_parent)) {
    e->fts_info = FTS_ERR;
    e->fts_errno = errno;
  } else if (e->fts_instr == FTS_FOLLOW) {
    __c_fts_stat(t, e, 1);
    e->fts_instr = FTS_NOINSTR;
  }
  return e;
}

static inline FTSENT *fts_read(FTS *t) {
  FTSENT *e = t->fts_cur;
  if (!t->started) {
    t->started = 1;
    FTSENT *roots = t->fts_child;
    t->fts_child = NULL;
    return __c_fts_next(t, roots, &t->root);
  }
  if (!e) {
    errno = 0;
    return NULL;
  }
  int instruction = e->fts_instr;
  e->fts_instr = FTS_NOINSTR;
  if (instruction == FTS_AGAIN ||
      (instruction == FTS_FOLLOW &&
       (e->fts_info == FTS_SL || e->fts_info == FTS_SLNONE))) {
    __c_fts_free(t->fts_child);
    t->fts_child = NULL;
    __c_fts_stat(t, e, instruction == FTS_FOLLOW || (t->fts_options & FTS_LOGICAL));
    return e;
  }
  if (e->fts_info == FTS_D) {
    if (instruction == FTS_SKIP) {
      __c_fts_free(t->fts_child);
      t->fts_child = NULL;
      e->fts_info = FTS_DP;
      return e;
    }
    if ((!t->fts_child || t->names_only) && !fts_children(t, 0) && errno) {
      e->fts_errno = errno;
      e->fts_info = FTS_DNR;
      return e;
    }
    FTSENT *first = t->fts_child;
    t->fts_child = NULL;
    return __c_fts_next(t, first, e);
  }
  FTSENT *next = e->fts_link, *parent = e->fts_parent;
  e->fts_link = NULL;
  __c_fts_free(e);
  return __c_fts_next(t, next, parent);
}

static inline int fts_close(FTS *t) {
  int result = __c_fts_enter(t, NULL);
  __c_fts_free(t->fts_child);
  FTSENT *e = t->fts_cur;
  while (e && e != &t->root) {
    FTSENT *parent = e->fts_parent;
    __c_fts_free(e);
    e = parent;
  }
  free(t->origin);
  free(t);
  return result;
}
#endif
