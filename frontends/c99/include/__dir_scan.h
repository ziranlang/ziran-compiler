/* Included for the two public dirent types. The callback signatures stay
 * distinct even though both layouts have 64-bit inode numbers and offsets. */
#define __c_item struct __c_dir_fn(dirent)

static inline int __c_dir_read(DIR *dir, __c_item *storage, __c_item **result) {
  __c_item *next = __c_dir_fn(readdir)(dir);
  if (next) {
    *storage = *next;
  }
  *result = next ? storage : NULL;
  return 0;
}

static inline int __c_dir_fn(alphasort)(const __c_item **a, const __c_item **b) {
  return strcoll((*a)->d_name, (*b)->d_name);
}

static inline int __c_dir_fn(scandir)(const char *path, __c_item ***items,
                                      int (*filter)(const __c_item *),
                                      int (*compare)(const __c_item **,
                                                     const __c_item **)) {
  DIR *dir = opendir(path);
  if (!dir) {
    return -1;
  }
  __c_item **list = calloc(dir->count, sizeof *list);
  if (!list) {
    closedir(dir);
    return __c_path_error(ENOMEM);
  }
  int count = 0;
  __c_item *entry;
  while ((entry = __c_dir_fn(readdir)(dir)) != NULL) {
    if (filter && !filter(entry)) {
      continue;
    }
    __c_item *copy = malloc(sizeof *copy);
    if (!copy) {
      while (count) {
        free(list[--count]);
      }
      free(list);
      closedir(dir);
      return __c_path_error(ENOMEM);
    }
    *copy = *entry;
    list[count++] = copy;
  }
  closedir(dir);
  if (compare) {
    for (int i = 1; i < count; ++i) {
      __c_item *current = list[i];
      int j = i;
      while (j) {
        const __c_item *a = list[j - 1], *b = current;
        if (compare(&a, &b) <= 0) {
          break;
        }
        list[j] = list[j - 1];
        --j;
      }
      list[j] = current;
    }
  }
  *items = list;
  return count;
}

static inline int __c_dir_fn(scandirat)(int fd, const char *path, __c_item ***items,
                                        int (*filter)(const __c_item *),
                                        int (*compare)(const __c_item **,
                                                       const __c_item **)) {
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? __c_dir_fn(scandir)(path, items, filter, compare) : -1;
}

#undef __c_item
#undef __c_dir_fn
#undef __c_dir_read
