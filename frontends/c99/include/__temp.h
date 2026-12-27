#ifndef ZIRAN_C99_LIBC_TEMP_H
#define ZIRAN_C99_LIBC_TEMP_H

/* Consume bytes from the host-backed random ID without changing rand()'s
 * sequence. Rejection above 247 keeps the 62 choices equally likely. */
static inline int __c_temp_digits(char *out, size_t n) {
  const char *alphabet =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  while (n) {
    char *hex = zxv_utf8(zxv_random_id());
    if (!hex) {
      return __c_path_error(ENOMEM);
    }
    for (int i = 0; i < 32 && n; i += 2) {
      int a = hex[i], b = hex[i + 1];
      int byte = (a <= '9' ? a - '0' : a - 'a' + 10) * 16 +
                 (b <= '9' ? b - '0' : b - 'a' + 10);
      if (byte < 248) {
        *out++ = alphabet[byte % 62];
        --n;
      }
    }
    free(hex);
  }
  return 0;
}

/* These historical name-only APIs do not reserve the resulting path. */
static inline char *mktemp(char *path) {
  size_t end = strlen(path), start = end;
  while (start && path[start - 1] == 'X') {
    --start;
  }
  if (end - start < 6) {
    errno = EINVAL;
    return NULL;
  }
  for (int i = 0; i < TMP_MAX; i++) {
    if (__c_temp_digits(path + start, end - start)) {
      return NULL;
    }
    if (!__c_find_path(path, 0)) {
      return errno == ENOENT ? path : NULL;
    }
  }
  errno = EEXIST;
  return NULL;
}

static inline char *tempnam(const char *dir, const char *prefix) {
  const char *setting = getenv("TMPDIR");
  if (setting) {
    dir = setting;
  }
  if (!dir) {
    dir = "/data/local/tmp";
  }
  if (!prefix) {
    prefix = "tempnam.";
  }
  size_t d = strlen(dir), p = strlen(prefix);
  if (d >= FILENAME_MAX || p >= FILENAME_MAX || d + p + 12 > FILENAME_MAX) {
    errno = ENAMETOOLONG;
    return NULL;
  }
  char *path = malloc(d + p + 12);
  if (!path) {
    errno = ENOMEM;
    return NULL;
  }
  memcpy(path, dir, d);
  path[d] = '/';
  memcpy(path + d + 1, prefix, p);
  memcpy(path + d + 1 + p, "XXXXXXXXXX", 11);
  if (mktemp(path)) {
    return path;
  }
  free(path);
  return NULL;
}

static inline int __c_temp_create(char *path, int suffix, int flags, int directory) {
  size_t end = strlen(path);
  if (suffix < 0 || (size_t)suffix > end ||
      (flags & ~(O_APPEND | O_SYNC | O_CLOEXEC))) {
    return __c_path_error(EINVAL);
  }
  end -= (size_t)suffix;
  size_t start = end;
  while (start && path[start - 1] == 'X') {
    --start;
  }
  if (end - start < 6) {
    return __c_path_error(EINVAL);
  }
  int saved = errno;
  for (int i = 0; i < TMP_MAX; ++i) {
    if (__c_temp_digits(path + start, end - start)) {
      return -1;
    }
    int result = directory ? __c_mkdir_mode(path, 0700)
                           : __c_fd_open(AT_FDCWD, path,
                                         flags | O_RDWR | O_CREAT | O_EXCL, 0600);
    if (result >= 0) {
      errno = saved;
      return result;
    }
    if (errno != EEXIST) {
      return -1;
    }
  }
  return __c_path_error(EEXIST);
}

static inline char *mkdtemp(char *path) {
  return __c_temp_create(path, 0, 0, 1) ? NULL : path;
}

static inline int mkstemp(char *path) {
  return __c_temp_create(path, 0, 0, 0);
}

static inline int mkostemp(char *path, int flags) {
  return __c_temp_create(path, 0, flags, 0);
}

static inline int mkstemps(char *path, int suffix) {
  return __c_temp_create(path, suffix, 0, 0);
}

static inline int mkostemps(char *path, int suffix, int flags) {
  return __c_temp_create(path, suffix, flags, 0);
}

static inline int mkstemp64(char *path) {
  return __c_temp_create(path, 0, 0, 0);
}

static inline int mkostemp64(char *path, int flags) {
  return __c_temp_create(path, 0, flags, 0);
}

static inline int mkstemps64(char *path, int suffix) {
  return __c_temp_create(path, suffix, 0, 0);
}

static inline int mkostemps64(char *path, int suffix, int flags) {
  return __c_temp_create(path, suffix, flags, 0);
}
#endif
