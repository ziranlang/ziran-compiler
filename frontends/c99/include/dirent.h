#ifndef ZIRAN_C99_LIBC_DIRENT_H
#define ZIRAN_C99_LIBC_DIRENT_H
#include <fcntl.h>

#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#define DT_WHT 14

#define IFTODT(mode) (((mode) & 0170000) >> 12)
#define DTTOIF(type) ((type) << 12)

#define __C_DIRENT_FIELDS                                                              \
  ino_t d_ino;                                                                         \
  off_t d_off;                                                                         \
  unsigned short d_reclen;                                                             \
  unsigned char d_type;                                                                \
  char d_name[256]

struct dirent {
  __C_DIRENT_FIELDS;
};

struct dirent64 {
  __C_DIRENT_FIELDS;
};

#undef __C_DIRENT_FIELDS

/* Each stream owns its names and cursor. The retained inode lets rewinddir
 * see new children and follow a directory rename without holding list nodes. */
typedef struct {
  int fd;
  __c_file *file;
  struct dirent *entries;
  size_t count, position;
  struct dirent64 wide;
} DIR;

static inline void __c_dir_append(DIR *dir, const char *leaf, __c_file *file) {
  struct dirent *item = &dir->entries[dir->count++];
  item->d_ino = file->ino;
  item->d_off = dir->count;
  item->d_reclen = sizeof *item;
  item->d_type = IFTODT(file->mode);
  strcpy(item->d_name, leaf);
}

static inline int __c_dir_refresh(DIR *dir) {
  const char *name = dir->file->name;
  if (!name) {
    dir->count = dir->position = 0;
    return 0;
  }
  size_t count = 2;
  for (__c_file *p = __c_files; p; p = p->next) {
    if (__c_child(p->name, name)) {
      count++;
    }
  }
  struct dirent *entries = calloc(count, sizeof *entries);
  if (!entries) {
    return __c_path_error(ENOMEM);
  }
  free(dir->entries);
  dir->entries = entries;
  dir->count = dir->position = 0;
  char parent[FILENAME_MAX];
  strcpy(parent, name);
  char *slash = strrchr(parent, '/');
  if (slash == parent) {
    parent[1] = 0;
  } else {
    *slash = 0;
  }
  __c_dir_append(dir, ".", dir->file);
  __c_dir_append(dir, "..", __c_at(parent));
  for (__c_file *p = __c_files; p; p = p->next) {
    const char *leaf = __c_child(p->name, name);
    if (leaf) {
      __c_dir_append(dir, leaf, __c_inode(p));
    }
  }
  return 0;
}

/* On success closedir owns the descriptor. A failed fdopendir leaves it
 * with its caller, including when the snapshot could not be allocated. */
static inline DIR *fdopendir(int fd) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return NULL;
  }
  if (!d->file || !d->file->directory) {
    errno = ENOTDIR;
    return NULL;
  }
  DIR *dir = calloc(1, sizeof *dir);
  if (!dir) {
    errno = ENOMEM;
    return NULL;
  }
  dir->file = d->file;
  dir->fd = fd;
  if (__c_dir_refresh(dir)) {
    free(dir);
    return NULL;
  }
  return dir;
}

static inline DIR *opendir(const char *path) {
  int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) {
    return NULL;
  }
  DIR *dir = fdopendir(fd);
  if (!dir) {
    close(fd);
  }
  return dir;
}

static inline int dirfd(DIR *dir) {
  return dir->fd;
}

static inline int closedir(DIR *dir) {
  int fd = dir->fd;
  free(dir->entries);
  free(dir);
  return close(fd);
}

static inline struct dirent *readdir(DIR *dir) {
  if (dir->position >= dir->count) {
    return NULL;
  }
  return &dir->entries[dir->position++];
}

static inline struct dirent64 *readdir64(DIR *dir) {
  struct dirent *item = readdir(dir);
  if (!item) {
    return NULL;
  }
  memcpy(&dir->wide, item, sizeof *item);
  return &dir->wide;
}

static inline long telldir(DIR *dir) {
  return (long)dir->position;
}

static inline void seekdir(DIR *dir, long location) {
  if (location >= 0 && (size_t)location <= dir->count) {
    dir->position = (size_t)location;
  }
}

static inline void rewinddir(DIR *dir) {
  dir->position = 0;
  __c_dir_refresh(dir);
}

#define __c_dir_fn(name) name
#define __c_dir_read readdir_r
#include <__dir_scan.h>
#define __c_dir_fn(name) name##64
#define __c_dir_read readdir64_r
#include <__dir_scan.h>
#endif
