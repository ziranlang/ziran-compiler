#ifndef ZIRAN_C99_PRLIMIT_H
#define ZIRAN_C99_PRLIMIT_H
#include <__identity.h>

/* Descriptor allocation belongs to the image. Core dump restrictions
 * must reach the kernel, since the process can fault outside the image. */
static inline int prlimit64(pid_t pid, int resource, const struct rlimit64 *update,
                            struct rlimit64 *previous) {
  if (pid && pid != getpid()) {
    errno = ESRCH;
    return -1;
  }
  struct rlimit64 current;
  if (update && resource == RLIMIT_CORE) {
    zx_value args[6] = {zxv_number(6), zxv_number(resource),
                        zxv_number((unsigned)update->rlim_cur),
                        zxv_number((unsigned)(update->rlim_cur >> 32)),
                        zxv_number((unsigned)update->rlim_max),
                        zxv_number((unsigned)(update->rlim_max >> 32))};
    zx_value data = zxv_call(zxv_native("host.resources"), zxv_array_from(args, 6));
    if (__c_info_status(data) < 0) {
      return -1;
    }
    current.rlim_cur = __c_limit_pair(data, 1);
    current.rlim_max = __c_limit_pair(data, 3);
  } else if (getrlimit64(resource, &current) < 0) {
    return -1;
  } else if (update) {
    if (update->rlim_cur > update->rlim_max) {
      errno = EINVAL;
      return -1;
    }
    if (update->rlim_max > current.rlim_max) {
      errno = EPERM;
      return -1;
    }
    if (resource == RLIMIT_NOFILE) {
      __c_nofile.current = update->rlim_cur;
      __c_nofile.maximum = update->rlim_max;
      __c_nofile.changed = 1;
    } else if (update->rlim_cur != current.rlim_cur ||
               update->rlim_max != current.rlim_max) {
      errno = ENOTSUP;
      return -1;
    }
  }
  if (previous) {
    previous->rlim_cur = current.rlim_cur;
    previous->rlim_max = current.rlim_max;
  }
  return 0;
}

static inline int prlimit(pid_t pid, int resource, const struct rlimit *update,
                          struct rlimit *previous) {
  struct rlimit64 next, prior;
  if (update) {
    next.rlim_cur =
        update->rlim_cur == RLIM_INFINITY ? RLIM64_INFINITY : update->rlim_cur;
    next.rlim_max =
        update->rlim_max == RLIM_INFINITY ? RLIM64_INFINITY : update->rlim_max;
  }
  if (prlimit64(pid, resource, update ? &next : NULL, previous ? &prior : NULL) < 0) {
    return -1;
  }
  if (previous) {
    previous->rlim_cur =
        prior.rlim_cur > RLIM_INFINITY ? RLIM_INFINITY : (rlim_t)prior.rlim_cur;
    previous->rlim_max =
        prior.rlim_max > RLIM_INFINITY ? RLIM_INFINITY : (rlim_t)prior.rlim_max;
  }
  return 0;
}

static inline int setrlimit64(int resource, const struct rlimit64 *update) {
  if (!update) {
    errno = EFAULT;
    return -1;
  }
  return prlimit64(0, resource, update, NULL);
}

static inline int setrlimit(int resource, const struct rlimit *update) {
  if (!update) {
    errno = EFAULT;
    return -1;
  }
  return prlimit(0, resource, update, NULL);
}
#endif
