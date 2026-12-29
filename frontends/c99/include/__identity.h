#ifndef ZIRAN_C99_IDENTITY_H
#define ZIRAN_C99_IDENTITY_H
#include <ziran_value.h>
#include <errno.h>
#include <__id_types.h>

static inline int __c_identity(int kind, pid_t pid, zx_value *values) {
  *values = zxv_call2(zxv_native("host.identity"), zxv_number(kind), zxv_number(pid));
  int error = (int)zxv_as_number(zxv_get(*values, zxv_number(0)));
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}

static inline int __c_file_identity(uid_t *uid, gid_t *gid) {
  zx_value values;
  if (__c_identity(1, 0, &values) < 0) {
    return -1;
  }
  *uid = (uid_t)(long)zxv_as_number(zxv_get(values, zxv_number(2)));
  if (__c_identity(2, 0, &values) < 0) {
    return -1;
  }
  *gid = (gid_t)(long)zxv_as_number(zxv_get(values, zxv_number(2)));
  return 0;
}

static inline double __c_identity_field(int kind, pid_t pid, int field) {
  zx_value data;
  if (__c_identity(kind, pid, &data) < 0) {
    return -1;
  }
  return zxv_as_number(zxv_get(data, zxv_number(field)));
}

static inline pid_t getpid(void) {
  return (pid_t)__c_identity_field(0, 0, 1);
}

static inline pid_t __getpid(void) {
  return getpid();
}

static inline pid_t getppid(void) {
  return (pid_t)__c_identity_field(0, 0, 2);
}

static inline pid_t gettid(void) {
  return (pid_t)__c_identity_field(0, 0, 3);
}

static inline pid_t getpgid(pid_t pid) {
  return (pid_t)__c_identity_field(3, pid, 1);
}

static inline pid_t getpgrp(void) {
  return getpgid(0);
}

static inline int setpgid(pid_t pid, pid_t group) {
  if (group < 0) {
    errno = EINVAL;
    return -1;
  }
  if (pid && pid != getpid()) {
    errno = ESRCH;
    return -1;
  }
  return (int)__c_identity_field(11, group, 1);
}

static inline int setpgrp(void) {
  return setpgid(0, 0);
}

static inline pid_t getsid(pid_t pid) {
  return (pid_t)__c_identity_field(4, pid, 1);
}

static inline pid_t setsid(void) {
  return (pid_t)__c_identity_field(6, 0, 1);
}

static inline uid_t getuid(void) {
  return (uid_t)(long)__c_identity_field(1, 0, 1);
}

static inline uid_t geteuid(void) {
  return (uid_t)(long)__c_identity_field(1, 0, 2);
}

static inline gid_t getgid(void) {
  return (gid_t)(long)__c_identity_field(2, 0, 1);
}

static inline gid_t getegid(void) {
  return (gid_t)(long)__c_identity_field(2, 0, 2);
}

static inline int __c_identity_triplet(int kind, unsigned *real, unsigned *effective,
                                       unsigned *saved) {
  if (!real || !effective || !saved) {
    errno = EFAULT;
    return -1;
  }
  zx_value data;
  if (__c_identity(kind, 0, &data) < 0) {
    return -1;
  }
  *real = (unsigned)zxv_as_number(zxv_get(data, zxv_number(1)));
  *effective = (unsigned)zxv_as_number(zxv_get(data, zxv_number(2)));
  *saved = (unsigned)zxv_as_number(zxv_get(data, zxv_number(3)));
  return 0;
}

static inline int getresuid(uid_t *real, uid_t *effective, uid_t *saved) {
  return __c_identity_triplet(1, real, effective, saved);
}

static inline int getresgid(gid_t *real, gid_t *effective, gid_t *saved) {
  return __c_identity_triplet(2, real, effective, saved);
}

static inline int getgroups(int size, gid_t *groups) {
  if (size < 0) {
    errno = EINVAL;
    return -1;
  }
  zx_value data;
  if (__c_identity(5, 0, &data) < 0) {
    return -1;
  }
  int count = (int)zxv_length(data) - 1;
  if (size) {
    if (size < count || (count && !groups)) {
      errno = size < count ? EINVAL : EFAULT;
      return -1;
    }
    for (int i = 0; i < count; i++) {
      groups[i] = (gid_t)zxv_as_number(zxv_get(data, zxv_number(i + 1)));
    }
  }
  return count;
}
#endif
