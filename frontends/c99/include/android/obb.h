#ifndef ZIRAN_C99_ANDROID_OBB_H
#define ZIRAN_C99_ANDROID_OBB_H
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

enum { AOBBINFO_OVERLAY = 1 };

typedef struct AObbInfo {
  int32_t version, flags;
  char *name;
} AObbInfo;

static inline uint32_t __c_obb_word(const unsigned char *p) {
  return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The last eight bytes identify a bounded, little-endian footer. Read only
 * its fixed fields and the package name, independent of the payload size. */
static inline AObbInfo *__c_obb_read(int fd) {
  unsigned char tag[8], fields[24];
  off64_t end = lseek64(fd, 0, SEEK_END);
  if (end < 33 || pread64(fd, tag, 8, end - 8) != 8 ||
      __c_obb_word(tag + 4) != 0x01059983U) {
    return NULL;
  }
  uint32_t size = __c_obb_word(tag);
  if (size < 25 || size > 32768 || size > end - 8) {
    return NULL;
  }
  off64_t start = end - 8 - size;
  if (pread64(fd, fields, 24, start) != 24 || __c_obb_word(fields) != 1) {
    return NULL;
  }
  uint32_t length = __c_obb_word(fields + 20);
  if (!length || length > size - 24) {
    return NULL;
  }
  AObbInfo *info = (AObbInfo *)malloc(sizeof(AObbInfo) + length + 1);
  if (!info) {
    return NULL;
  }
  info->version = (int32_t)__c_obb_word(fields + 4);
  info->flags = (int32_t)__c_obb_word(fields + 8);
  info->name = (char *)(info + 1);
  if (pread64(fd, info->name, length, start + 24) != (ssize_t)length) {
    free(info);
    return NULL;
  }
  info->name[length] = 0;
  return info;
}

static inline AObbInfo *AObbScanner_getObbInfo(const char *filename) {
  int fd = open(filename, O_RDONLY);
  if (fd < 0) {
    return NULL;
  }
  AObbInfo *info = __c_obb_read(fd);
  close(fd);
  return info;
}

static inline void AObbInfo_delete(AObbInfo *info) {
  free(info);
}

static inline const char *AObbInfo_getPackageName(AObbInfo *info) {
  return info->name;
}

static inline int32_t AObbInfo_getVersion(AObbInfo *info) {
  return info->version;
}

static inline int32_t AObbInfo_getFlags(AObbInfo *info) {
  return info->flags;
}
#endif
