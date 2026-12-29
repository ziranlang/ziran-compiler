#ifndef ZIRAN_C99_SYS_IPC_H
#define ZIRAN_C99_SYS_IPC_H
#include <sys/stat.h>
#include <__id_types.h>
#include <__identity.h>
#define IPC_PRIVATE ((key_t)0)
#define IPC_CREAT 01000
#define IPC_EXCL 02000
#define IPC_NOWAIT 04000
#define IPC_RMID 0
#define IPC_SET 1
#define IPC_STAT 2

struct ipc_perm {
  key_t key;
  uid_t uid;
  gid_t gid;
  uid_t cuid;
  gid_t cgid;
  mode_t mode;
  unsigned short seq;
};

static inline key_t ftok(const char *path, int project) {
  struct stat info;
  if (stat(path, &info)) {
    return (key_t)-1;
  }
  return (key_t)(((unsigned)project << 24) | ((info.st_dev & 255) << 16) |
                 (info.st_ino & 65535));
}
#endif
