#ifndef ZIRAN_C99_LIBC_GLOB_H
#define ZIRAN_C99_LIBC_GLOB_H
#include <dirent.h>
#include <sys/stat.h>
#include <fnmatch.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define GLOB_APPEND 1
#define GLOB_DOOFFS 2
#define GLOB_ERR 4
#define GLOB_MARK 8
#define GLOB_NOCHECK 16
#define GLOB_NOSORT 32
#define GLOB_BRACE 128
#define GLOB_MAGCHAR 256
#define GLOB_NOMAGIC 512
#define GLOB_NOESCAPE 8192
#define GLOB_NOSPACE (-1)
#define GLOB_ABORTED (-2)
#define GLOB_NOMATCH (-3)

typedef struct {
  size_t gl_pathc, gl_matchc, gl_offs;
  int gl_flags;
  char **gl_pathv;
  int (*gl_errfunc)(const char *, int);
} glob_t;

static inline void globfree(glob_t *g) {
  if (g->gl_pathv) {
    for (size_t i = 0; i < g->gl_pathc; i++) {
      free(g->gl_pathv[g->gl_offs + i]);
    }
    free(g->gl_pathv);
    g->gl_pathv = NULL;
  }
}

static inline int __c_glob_add(glob_t *g, const char *path, int found) {
  size_t capacity = (size_t)-1 / sizeof(char *);
  if (g->gl_offs > capacity - 2 || g->gl_pathc > capacity - g->gl_offs - 2) {
    return GLOB_NOSPACE;
  }
  size_t pos = g->gl_offs + g->gl_pathc;
  char *name = malloc(strlen(path) + 1);
  if (!name) {
    return GLOB_NOSPACE;
  }
  strcpy(name, path);
  char **list = realloc(g->gl_pathv, (pos + 2) * sizeof(char *));
  if (!list) {
    free(name);
    return GLOB_NOSPACE;
  }
  if (!g->gl_pathc) {
    for (size_t i = 0; i < g->gl_offs; i++) {
      list[i] = NULL;
    }
  }
  g->gl_pathv = list;
  list[pos] = name;
  list[pos + 1] = NULL;
  g->gl_pathc++;
  g->gl_matchc += found;
  return 0;
}

static inline int __c_glob_compare(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Resolve literal components directly, including inaccessible parents and
 * dangling symlinks. Open directories only for pattern components. */
static inline int __c_glob_walk(glob_t *g, const char *p, char *path, size_t used) {
  int noescape = g->gl_flags & GLOB_NOESCAPE;
  while (*p) {
    if (*p == '/') {
      if (used >= FILENAME_MAX - 1) {
        return GLOB_NOSPACE;
      }
      path[used++] = '/';
      p++;
      continue;
    }
    const char *end = p;
    int wild = 0;
    while (*end && *end != '/') {
      if (*end == '\\' && !noescape && end[1] && end[1] != '/') {
        ++end;
      } else if (*end == '*' || *end == '?' || *end == '[') {
        wild = 1;
      }
      ++end;
    }
    if (!wild) {
      while (p != end) {
        if (used >= FILENAME_MAX - 1) {
          return GLOB_NOSPACE;
        }
        if (*p == '\\' && !noescape && p + 1 < end) {
          p++;
        }
        path[used++] = *p++;
      }
      continue;
    }
    g->gl_flags |= GLOB_MAGCHAR;
    path[used] = 0;
    const char *parent = used ? path : ".";
    DIR *dir = opendir(parent);
    if (!dir) {
      int code = errno;
      if (code == ENOENT || code == ENOTDIR) {
        return 0;
      }
      int aborting = g->gl_errfunc && g->gl_errfunc(parent, code);
      return aborting || (g->gl_flags & GLOB_ERR) ? GLOB_ABORTED : 0;
    }
    size_t length = end - p;
    char *part = malloc(length + 1);
    if (!part) {
      closedir(dir);
      return GLOB_NOSPACE;
    }
    memcpy(part, p, length);
    part[length] = 0;
    int result = 0;
    for (struct dirent *e = readdir(dir); e; e = readdir(dir)) {
      if (fnmatch(part, e->d_name, FNM_PERIOD | (noescape ? FNM_NOESCAPE : 0))) {
        continue;
      }
      size_t n = strlen(e->d_name);
      if (n >= FILENAME_MAX - used) {
        result = GLOB_NOSPACE;
        break;
      }
      memcpy(path + used, e->d_name, n);
      result = __c_glob_walk(g, end, path, used + n);
      if (result) {
        break;
      }
    }
    free(part);
    closedir(dir);
    return result;
  }
  path[used] = 0;
  struct stat info;
  if (!used || lstat(path, &info)) {
    return 0;
  }
  if (path[used - 1] == '/' && (stat(path, &info) || !S_ISDIR(info.st_mode))) {
    return 0;
  }
  if ((g->gl_flags & GLOB_MARK) && path[used - 1] != '/' && !stat(path, &info) &&
      S_ISDIR(info.st_mode)) {
    if (used >= FILENAME_MAX - 1) {
      return GLOB_NOSPACE;
    }
    path[used++] = '/';
    path[used] = 0;
  }
  return __c_glob_add(g, path, 1);
}

/* Split at commas at the current nesting level. Sort the combined matches
 * only after all alternatives for this invocation have been visited. */
static inline int __c_glob_expand(glob_t *g, const char *pattern, char *path) {
  if (g->gl_flags & GLOB_BRACE) {
    const char *open = NULL, *end = NULL;
    int depth = 0, split = 0;
    for (const char *s = pattern; *s; s++) {
      if (*s == '\\' && s[1] && !(g->gl_flags & GLOB_NOESCAPE)) {
        s++;
        continue;
      }
      if (*s == '{') {
        if (!depth) {
          open = s;
        }
        depth++;
      } else if (*s == ',' && depth == 1) {
        split = 1;
      } else if (*s == '}' && depth && !--depth && split) {
        end = s;
        break;
      }
    }
    if (end) {
      char *part = malloc(strlen(pattern) + 1);
      if (!part) {
        return GLOB_NOSPACE;
      }
      size_t prefix = open - pattern;
      memcpy(part, pattern, prefix);
      const char *start = open + 1;
      int result = 0;
      for (const char *s = start; s <= end; s++) {
        if (s < end && *s == '\\' && !(g->gl_flags & GLOB_NOESCAPE)) {
          s++;
          continue;
        }
        if (s == end || (*s == ',' && !depth)) {
          size_t n = s - start;
          memcpy(part + prefix, start, n);
          strcpy(part + prefix + n, end + 1);
          result = __c_glob_expand(g, part, path);
          if (result) {
            break;
          }
          start = s + 1;
        } else if (*s == '{') {
          depth++;
        } else if (*s == '}') {
          depth--;
        }
      }
      free(part);
      return result;
    }
  }
  return __c_glob_walk(g, pattern, path, 0);
}

static inline int glob(const char *pattern, int flags, int (*errors)(const char *, int),
                       glob_t *g) {
  if (!(flags & GLOB_APPEND)) {
    g->gl_pathv = NULL;
    g->gl_pathc = 0;
    if (!(flags & GLOB_DOOFFS)) {
      g->gl_offs = 0;
    }
  }
  g->gl_matchc = 0;
  g->gl_flags = flags & ~GLOB_MAGCHAR;
  g->gl_errfunc = errors;
  if (flags & ~(GLOB_APPEND | GLOB_DOOFFS | GLOB_ERR | GLOB_MARK | GLOB_NOCHECK |
                GLOB_NOSORT | GLOB_BRACE | GLOB_NOMAGIC | GLOB_NOESCAPE)) {
    errno = EINVAL;
    return GLOB_ABORTED;
  }
  if (strlen(pattern) >= FILENAME_MAX) {
    return GLOB_NOSPACE;
  }
  char path[FILENAME_MAX];
  size_t old = g->gl_pathc;
  int code = __c_glob_expand(g, pattern, path);
  if (code) {
    return code;
  }
  if (!g->gl_matchc) {
    if ((flags & GLOB_NOCHECK) ||
        ((flags & GLOB_NOMAGIC) && !(g->gl_flags & GLOB_MAGCHAR))) {
      return __c_glob_add(g, pattern, 0);
    }
    return GLOB_NOMATCH;
  }
  if (!(flags & GLOB_NOSORT) && g->gl_matchc > 1) {
    qsort(g->gl_pathv + g->gl_offs + old, g->gl_matchc, sizeof(char *),
          __c_glob_compare);
  }
  return 0;
}
#endif
