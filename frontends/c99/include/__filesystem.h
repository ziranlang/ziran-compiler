#ifndef ZIRAN_FILESYSTEM_H
#define ZIRAN_FILESYSTEM_H
#include <__identity.h>

struct __c_xattr {
  char *name;
  unsigned char *value;
  size_t size;
  struct __c_xattr *next;
};

/* The portable C file namespace lives in the ZX image. Open streams retain
 * the file independently of its name, so rename and unlink preserve handles.
 * Files in the embedding system require the explicit files service. */
typedef struct __c_file {
  char *name;
  unsigned char *data;
  size_t capacity, length, handles;
  int directory, memfd, seals, tmp_linkable;
  int shared_region, region_prot;
  struct __c_endpoint *fifo;
  long modified, accessed, changed;
  long modified_ns, accessed_ns;
  unsigned long ino;
  unsigned mode;
  uid_t uid;
  gid_t gid;
  int owner_error;
  size_t aliases;
  char *symlink;
  struct __c_xattr *attributes;
  void (*truncate_spans)(struct __c_file *, size_t);
  struct __c_file *inode;
  struct __c_file *next;
} __c_file;

/* Keep the creation-time error on hosts without process credentials. Files
 * remain usable, but metadata must never report zero-filled IDs as root. */
static inline void __c_record_owner(__c_file *file) {
  int saved = errno;
  if (__c_file_identity(&file->uid, &file->gid) < 0) {
    file->owner_error = errno;
  }
  errno = saved;
}

static inline int __c_is_fifo(const __c_file *file) {
  return (file->mode & 0170000) == 0010000;
}

__c_file *__c_files;

/* Tentative definitions link once per image. Initialize the namespace lazily
 * so all translation units share the working directory, mask and inodes. */
struct __c_namespace {
  char cwd[FILENAME_MAX];
  __c_file root;
  unsigned long next_ino;
  unsigned creation_mask;
};
struct __c_namespace __c_namespace_state;

static inline struct __c_namespace *__c_namespace_get(void) {
  struct __c_namespace *state = &__c_namespace_state;
  if (!state->next_ino) {
    state->cwd[0] = '/';
    state->root.name = "/";
    state->root.directory = 1;
    state->root.mode = 0040755;
    state->root.ino = 1;
    __c_record_owner(&state->root);
    state->next_ino = 2;
    state->creation_mask = 0022;
  }
  return state;
}

#define __c_cwd (__c_namespace_get()->cwd)
#define __c_root (__c_namespace_get()->root)
#define __c_next_ino (__c_namespace_get()->next_ino)
#define __c_creation_mask (__c_namespace_get()->creation_mask)

/* Hard links keep the underlying file alive after its original name is gone. */
static inline __c_file *__c_inode(__c_file *entry) {
  return entry && entry->inode ? entry->inode : entry;
}

#include <__notify_events.h>

double __zxv_now(void);

static inline long __c_file_time(void) {
  return (long)(__zxv_now() / 1000.0);
}

static inline __c_file **__c_lookup(const char *path) {
  __c_file **entry = &__c_files;
  while (*entry && strcmp((*entry)->name, path)) {
    entry = &(*entry)->next;
  }
  return entry;
}

static inline __c_file *__c_at(const char *path) {
  return !strcmp(path, "/") ? &__c_root : *__c_lookup(path);
}

/* Resolve each directory while traversing, including before '..'. The final
 * component may be absent when creating or renaming a file. */
static inline int __c_resolve_ex(const char *path, char *out, int follow, int missing,
                                 int depth) {
  if (depth > 40) {
    return -2;
  }
  if (!path || !*path) {
    return -1;
  }
  strcpy(out, *path == '/' ? "/" : __c_cwd);
  size_t used = strlen(out);
  while (*path) {
    while (*path == '/') {
      path++;
    }
    if (!*path) {
      break;
    }
    __c_file *parent = __c_at(out);
    if (parent && !(parent->mode & 0100)) {
      return -6;
    }
    const char *part = path;
    while (*path && *path != '/') {
      path++;
    }
    size_t n = path - part;
    if (n == 1 && part[0] == '.') {
      continue;
    }
    if (n == 2 && part[0] == '.' && part[1] == '.') {
      while (used > 1 && out[used - 1] != '/') {
        used--;
      }
      if (used > 1) {
        used--;
      }
      out[used] = 0;
      continue;
    }
    size_t parent_len = used;
    if (used > 1) {
      used++;
    }
    if (n > 255 || used >= FILENAME_MAX || n >= FILENAME_MAX - used) {
      return -4;
    }
    out[used - 1] = '/';
    memcpy(out + used, part, n);
    used += n;
    out[used] = 0;
    __c_file *entry = __c_inode(__c_at(out));
    if (entry && entry->symlink && (follow || *path)) {
      const char *target = entry->symlink;
      size_t prefix = target[0] == '/' ? 0 : parent_len;
      size_t length = prefix + strlen(target) + strlen(path) + 2;
      if (length > FILENAME_MAX + 1) {
        return -4;
      }
      char *expanded = malloc(length);
      if (!expanded) {
        return -5;
      }
      memcpy(expanded, out, prefix);
      if (prefix > 1) {
        expanded[prefix++] = '/';
      }
      strcpy(expanded + prefix, target);
      strcat(expanded, path);
      int status = __c_resolve_ex(expanded, out, follow, missing, depth + 1);
      free(expanded);
      return status;
    }
    if (*path && (entry ? !entry->directory : !missing)) {
      return entry ? -3 : -1;
    }
  }
  return 0;
}

/* POSIX path operations use the same image-local inodes as fopen. */
static inline int __c_path_error(int error) {
  errno = error;
  return -1;
}

static inline int __c_path_name(const char *path, char *name, int follow) {
  int result = __c_resolve_ex(path, name, follow, 0, 0);
  if (!result) {
    return 0;
  }
  if (result == -6) {
    return __c_path_error(EACCES);
  }
  if (result == -2) {
    return __c_path_error(ELOOP);
  }
  if (result == -3) {
    return __c_path_error(ENOTDIR);
  }
  if (result == -4) {
    return __c_path_error(ENAMETOOLONG);
  }
  if (result == -5) {
    return __c_path_error(ENOMEM);
  }
  return __c_path_error(ENOENT);
}

static inline int __c_resolve(const char *path, char *out) {
  return __c_resolve_ex(path, out, 1, 0, 0);
}

static inline int __c_entry_name(const char *path, char *out) {
  return __c_resolve_ex(path, out, 0, 0, 0);
}

static inline __c_file *__c_stat(const char *path) {
  char name[FILENAME_MAX];
  return __c_resolve(path, name) ? NULL : __c_inode(__c_at(name));
}

static inline __c_file *__c_create(const char *name, int directory) {
  __c_file *file = calloc(1, sizeof(__c_file));
  if (!file) {
    return NULL;
  }
  __c_record_owner(file);
  file->directory = directory;
  file->modified = file->accessed = file->changed = __c_file_time();
  file->mode = (directory ? 0040777 : 0100666) & ~__c_creation_mask;
  file->ino = __c_next_ino++;
  /* Anonymous inodes have no directory entry or namespace events. */
  if (!name) {
    return file;
  }
  file->name = malloc(strlen(name) + 1);
  if (!file->name) {
    free(file);
    return NULL;
  }
  strcpy(file->name, name);
  file->next = __c_files;
  __c_files = file;
  __c_file_event(file, name, __C_IN_CREATE, 0);
  return file;
}

static inline int __c_make_link(const char *target, const char *name, int symbolic,
                                __c_file *inode) {
  char path[FILENAME_MAX];
  if ((symbolic && !*target) || __c_entry_name(name, path) || __c_at(path)) {
    return -1;
  }
  if (!symbolic && (!inode || inode->directory)) {
    return -1;
  }
  char *dest = NULL;
  if (symbolic) {
    dest = malloc(strlen(target) + 1);
    if (!dest) {
      return -1;
    }
    strcpy(dest, target);
  }
  __c_file *entry = __c_create(path, 0);
  if (!entry) {
    free(dest);
    return -1;
  }
  if (symbolic) {
    entry->symlink = dest;
    entry->mode = 0120777;
    entry->length = strlen(target);
  } else {
    entry->inode = inode;
    inode->tmp_linkable = 0;
    inode->aliases++;
    inode->changed = __c_file_time();
  }
  return 0;
}

static inline int __c_link(const char *target, const char *name, int symbolic) {
  return __c_make_link(target, name, symbolic, symbolic ? NULL : __c_stat(target));
}

static inline int __c_mkdir(const char *path) {
  char name[FILENAME_MAX];
  if (__c_entry_name(path, name) || __c_at(name)) {
    return -1;
  }
  return __c_create(name, 1) ? 0 : -1;
}

static inline int __c_chdir(const char *path) {
  __c_file *dir = __c_stat(path);
  if (!dir || !dir->directory) {
    return -1;
  }
  strcpy(__c_cwd, dir->name);
  return 0;
}

static inline int __c_below(const char *name, const char *parent) {
  size_t n = strlen(parent);
  return !strncmp(name, parent, n) && name[n] == '/';
}

static inline const char *__c_child(const char *name, const char *parent) {
  const char *leaf;
  if (!strcmp(parent, "/")) {
    leaf = name + 1;
  } else if (__c_below(name, parent)) {
    leaf = name + strlen(parent) + 1;
  } else {
    return NULL;
  }
  return strchr(leaf, '/') ? NULL : leaf;
}

static inline void __c_dispose(__c_file *file) {
  if (!file->name && !file->handles && !file->aliases) {
    __c_file_event(file, NULL, __C_IN_DELETE_SELF, 0);
    while (file->attributes) {
      struct __c_xattr *item = file->attributes;
      file->attributes = item->next;
      free(item->value);
      free(item->name);
      free(item);
    }
    free(file->symlink);
    free(file->data);
    free(file);
  }
}

static inline int remove(const char *path) {
  char name[FILENAME_MAX];
  if (__c_entry_name(path, name)) {
    return -1;
  }
  __c_file **entry = __c_lookup(name), *file = *entry;
  if (!file) {
    return -1;
  }
  if (file->directory) {
    if (!strcmp(name, __c_cwd)) {
      return -1;
    }
    for (__c_file *p = __c_files; p; p = p->next) {
      if (__c_below(p->name, name)) {
        return -1;
      }
    }
  }
  __c_file_event(__c_inode(file), name, __C_IN_DELETE, 0);
  *entry = file->next;
  free(file->name);
  file->name = NULL;
  file->next = NULL;
  if (file->inode) {
    file->inode->aliases--;
    file->inode->changed = __c_file_time();
    __c_dispose(file->inode);
  }
  __c_dispose(file);
  return 0;
}

/* Return the direction of a name change in a move or two-way exchange. */
static inline int __c_move_side(const char *name, const char *src, const char *dst,
                                int exchange) {
  if (!strcmp(name, src) || __c_below(name, src)) {
    return 1;
  }
  if (exchange && (!strcmp(name, dst) || __c_below(name, dst))) {
    return -1;
  }
  return 0;
}

/* Prepare all replacement names first. A failed allocation must leave the
 * original tree, current directory and any destination untouched. */
static inline int __c_move_names(const char *src, const char *dst, int exchange) {
  __c_file *file = *__c_lookup(src), *existing = __c_at(dst);
  if (!file || (exchange && !existing) ||
      (!exchange && existing && existing->directory != file->directory)) {
    return -1;
  }
  if (__c_inode(file) == __c_inode(existing)) {
    return 0;
  }
  if (__c_below(dst, src) || (exchange && __c_below(src, dst)) ||
      existing == &__c_root) {
    return -1;
  }
  size_t a = strlen(src), b = strlen(dst), count = 0;
  char cwd[FILENAME_MAX];
  int side = __c_move_side(__c_cwd, src, dst, exchange);
  if (side) {
    const char *suffix = __c_cwd + (side > 0 ? a : b);
    if ((side > 0 ? b : a) + strlen(suffix) >= FILENAME_MAX) {
      return -1;
    }
    strcpy(cwd, side > 0 ? dst : src);
    strcat(cwd, suffix);
  }
  for (__c_file *p = __c_files; p; p = p->next) {
    if (__c_move_side(p->name, src, dst, exchange)) {
      count++;
    }
  }
  char **names = calloc(count, sizeof(char *));
  if (!names) {
    return -1;
  }
  size_t i = 0;
  for (__c_file *p = __c_files; p; p = p->next) {
    int direction = __c_move_side(p->name, src, dst, exchange);
    if (!direction) {
      continue;
    }
    const char *suffix = p->name + (direction > 0 ? a : b);
    size_t n = (direction > 0 ? b : a) + strlen(suffix);
    if (n >= FILENAME_MAX || !(names[i] = malloc(n + 1))) {
      break;
    }
    strcpy(names[i], direction > 0 ? dst : src);
    strcat(names[i], suffix);
    i++;
  }
  if (i < count || (!exchange && existing && remove(dst))) {
    while (i) {
      free(names[--i]);
    }
    free(names);
    return -1;
  }
  __c_file_move(file, src, dst);
  if (exchange) {
    __c_file_move(existing, dst, src);
  }
  i = 0;
  for (__c_file *p = __c_files; p; p = p->next) {
    if (__c_move_side(p->name, src, dst, exchange)) {
      free(p->name);
      p->name = names[i++];
    }
  }
  if (side) {
    strcpy(__c_cwd, cwd);
  }
  free(names);
  return 0;
}

static inline int rename(const char *from, const char *to) {
  char src[FILENAME_MAX], dst[FILENAME_MAX];
  if (__c_entry_name(from, src) || __c_entry_name(to, dst)) {
    return -1;
  }
  return __c_move_names(src, dst, 0);
}
#endif
