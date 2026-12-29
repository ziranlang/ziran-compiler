#ifndef ZIRAN_C99_DIR_ENTRIES_H
#define ZIRAN_C99_DIR_ENTRIES_H
#include <fcntl.h>

#define __C_IFTODT(mode) (((mode) & 0170000) >> 12)

/* Both directory streams and raw reads enumerate the same image entries.
 * The list cursor is local to one walk, never retained across namespace edits. */
static inline __c_file *__c_dir_next(__c_file *dir, __c_file **cursor, off64_t index,
                                     const char **leaf) {
  if (!index) {
    *leaf = ".";
    return dir;
  }
  if (index == 1) {
    char parent[FILENAME_MAX];
    strcpy(parent, dir->name);
    char *slash = strrchr(parent, '/');
    if (slash == parent) {
      parent[1] = 0;
    } else {
      *slash = 0;
    }
    *leaf = "..";
    return __c_at(parent);
  }
  while (*cursor) {
    __c_file *entry = *cursor;
    *cursor = entry->next;
    *leaf = __c_child(entry->name, dir->name);
    if (*leaf) {
      return __c_inode(entry);
    }
  }
  return NULL;
}
#endif
