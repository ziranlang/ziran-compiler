#ifndef ZIRAN_C99_SYS_IPC_H
#define ZIRAN_C99_SYS_IPC_H
#include <sys/stat.h>

typedef int key_t;

static inline key_t ftok(const char *path, int project) {
  struct stat info;
  if (stat(path, &info)) {
    return (key_t)-1;
  }
  return (key_t)(((unsigned)project << 24) | ((info.st_dev & 255) << 16) |
                 (info.st_ino & 65535));
}
#endif
