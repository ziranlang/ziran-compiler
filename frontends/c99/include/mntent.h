#ifndef ZIRAN_MNTENT_H
#define ZIRAN_MNTENT_H
#include <stdio.h>
#include <string.h>

struct mntent {
  char *mnt_fsname, *mnt_dir, *mnt_type, *mnt_opts;
  int mnt_freq, mnt_passno;
};

static inline FILE *setmntent(const char *path, const char *mode) {
  return fopen(path, mode);
}

static inline int endmntent(FILE *f) {
  if (f) {
    fclose(f);
  }
  return 1;
}

static inline char *hasmntopt(const struct mntent *entry, const char *option) {
  size_t n = strlen(option);
  if (!n) {
    return NULL;
  }
  char *start = entry->mnt_opts;
  while (start && *start) {
    if (!strncmp(start, option, n) &&
        (!start[n] || start[n] == ',' || start[n] == '=')) {
      return start;
    }
    start = strchr(start, ',');
    if (start) {
      start++;
    }
  }
  return NULL;
}

/* The four strings refer to the caller's buffer. Android also requires both
 * integer columns and leaves backslash escapes intact. */
static inline struct mntent *getmntent_r(FILE *f, struct mntent *entry, char *buf,
                                         int size) {
  if (size < 2) {
    return NULL;
  }
  while (fgets(buf, size, f)) {
    char *p = buf;
    const char *space = " \t\r\n";
    char *parts[6];
    int count = 0;
    while (count < 6) {
      p += strspn(p, space);
      if (!*p || *p == '#') {
        break;
      }
      parts[count++] = p;
      p += strcspn(p, space);
      if (*p) {
        *p++ = 0;
      }
    }
    if (count != 6) {
      continue;
    }
    char *end;
    long freq = strtol(parts[4], &end, 10);
    if (end == parts[4] || *end) {
      continue;
    }
    long pass = strtol(parts[5], &end, 10);
    if (end == parts[5]) {
      continue;
    }
    entry->mnt_freq = (int)freq;
    entry->mnt_passno = (int)pass;
    entry->mnt_fsname = parts[0];
    entry->mnt_dir = parts[1];
    entry->mnt_type = parts[2];
    entry->mnt_opts = parts[3];
    return entry;
  }
  return NULL;
}

static inline struct mntent *getmntent(FILE *f) {
  static char buffer[4096];
  static struct mntent entry;
  return getmntent_r(f, &entry, buffer, sizeof buffer);
}
#endif
