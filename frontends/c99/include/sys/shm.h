#ifndef ZIRAN_C99_SYS_SHM_H
#define ZIRAN_C99_SYS_SHM_H
#include <sys/ipc.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include <__sysconf.h>
#include <__signal_core.h>

#define SHMMNI 4096
#define SHMLBA getpagesize()
#define SHM_R 0400
#define SHM_W 0200
#define SHM_DEST 01000
#define SHM_HUGETLB 04000
#define SHM_RDONLY 010000
#define SHM_RND 020000
#define SHM_REMAP 040000
#define SHM_EXEC 0100000

typedef unsigned long shmatt_t;

struct shmid_ds {
  struct ipc_perm shm_perm;
  size_t shm_segsz;
  time_t shm_atime, shm_dtime, shm_ctime;
  pid_t shm_cpid, shm_lpid;
  shmatt_t shm_nattch;
};

/* Each C image owns one IPC namespace. Every attachment has a distinct
 * page-aligned pointer range. Only the segment holds the shared contents. */
struct __c_segment {
  struct __c_segment *next;
  int id;
  size_t rounded;
  unsigned char *bytes;
  struct shmid_ds info;
};

struct __c_attachment {
  struct __c_attachment *next;
  struct __c_segment *segment;
  unsigned char *base;
  int readonly;
};
struct __c_segment *__c_segments;
struct __c_attachment *__c_attachments;
unsigned __c_segment_serial;
int __c_segment_count;

/* Called at C memory accesses only in images that can attach segments. */
static inline void *__c_view_address(void *address, unsigned writing) {
  for (struct __c_attachment *v = __c_attachments; v; v = v->next) {
    uintptr_t offset = (uintptr_t)address - (uintptr_t)v->base;
    if (offset < v->segment->rounded) {
      if (writing && v->readonly) {
        raise(SIGSEGV);
        abort();
      }
      return v->segment->bytes + offset;
    }
  }
  return address;
}

static inline int __c_shm_error(int error) {
  errno = error;
  return -1;
}

static inline struct __c_segment **__c_shm_slot(int id) {
  struct __c_segment **slot = &__c_segments;
  while (*slot && (*slot)->id != id) {
    slot = &(*slot)->next;
  }
  return slot;
}

static inline void __c_shm_destroy(struct __c_segment **slot) {
  struct __c_segment *s = *slot;
  *slot = s->next;
  free(s->bytes);
  free(s);
  __c_segment_count--;
}

static inline int shmget(key_t key, size_t size, int flags) {
  if (key != IPC_PRIVATE) {
    for (struct __c_segment *s = __c_segments; s; s = s->next) {
      if (s->info.shm_perm.key != key) {
        continue;
      }
      if ((flags & (IPC_CREAT | IPC_EXCL)) == (IPC_CREAT | IPC_EXCL)) {
        return __c_shm_error(EEXIST);
      }
      if (size > s->info.shm_segsz) {
        return __c_shm_error(EINVAL);
      }
      int want = (flags | (flags >> 3) | (flags >> 6)) & 7;
      if (want & ~(s->info.shm_perm.mode >> 6)) {
        return __c_shm_error(EACCES);
      }
      return s->id;
    }
    if (!(flags & IPC_CREAT)) {
      return __c_shm_error(ENOENT);
    }
  }
  if (!size) {
    return __c_shm_error(EINVAL);
  }
  if (flags & SHM_HUGETLB) {
    return __c_shm_error(ENOTSUP);
  }
  if (__c_segment_count >= SHMMNI || __c_segment_serial > INT_MAX) {
    return __c_shm_error(ENOSPC);
  }
  size_t mask = getpagesize() - 1;
  if (size > (size_t)-1 - mask) {
    return __c_shm_error(ENOMEM);
  }
  struct __c_segment *s = calloc(1, sizeof *s);
  if (!s) {
    return __c_shm_error(ENOMEM);
  }
  s->rounded = (size + mask) & ~mask;
  s->bytes = calloc(1, s->rounded);
  if (!s->bytes) {
    free(s);
    return __c_shm_error(ENOMEM);
  }
  s->info.shm_perm.key = key;
  s->info.shm_perm.mode = flags & 0777;
  s->info.shm_perm.uid = s->info.shm_perm.cuid = geteuid();
  s->info.shm_perm.gid = s->info.shm_perm.cgid = getegid();
  s->info.shm_segsz = size;
  s->info.shm_ctime = __c_file_time();
  s->info.shm_cpid = getpid();
  s->id = (int)__c_segment_serial++;
  s->next = __c_segments;
  __c_segments = s;
  __c_segment_count++;
  return s->id;
}

static inline void *shmat(int id, const void *address, int flags) {
  struct __c_segment *s = *__c_shm_slot(id);
  if (!s || (!address && (flags & SHM_REMAP)) ||
      (!(flags & SHM_RND) && (uintptr_t)address % SHMLBA)) {
    errno = EINVAL;
    return (void *)-1;
  }
  if (address || (flags & SHM_EXEC)) {
    errno = ENOTSUP;
    return (void *)-1;
  }
  int want = SHM_R | ((flags & SHM_RDONLY) ? 0 : SHM_W);
  if (want & ~s->info.shm_perm.mode) {
    errno = EACCES;
    return (void *)-1;
  }
  struct __c_attachment *v = malloc(sizeof *v);
  if (!v || !(v->base = aligned_alloc(SHMLBA, s->rounded))) {
    free(v);
    errno = ENOMEM;
    return (void *)-1;
  }
  v->readonly = flags & SHM_RDONLY;
  v->segment = s;
  v->next = __c_attachments;
  __c_attachments = v;
  s->info.shm_nattch++;
  s->info.shm_atime = __c_file_time();
  s->info.shm_lpid = getpid();
  return v->base;
}

static inline int shmdt(const void *address) {
  struct __c_attachment **slot = &__c_attachments;
  while (*slot && (*slot)->base != address) {
    slot = &(*slot)->next;
  }
  struct __c_attachment *v = *slot;
  if (!v) {
    return __c_shm_error(EINVAL);
  }
  struct __c_segment *s = v->segment;
  *slot = v->next;
  free(v->base);
  free(v);
  s->info.shm_dtime = __c_file_time();
  s->info.shm_lpid = getpid();
  if (!--s->info.shm_nattch && (s->info.shm_perm.mode & SHM_DEST)) {
    __c_shm_destroy(__c_shm_slot(s->id));
  }
  return 0;
}

static inline int shmctl(int id, int command, struct shmid_ds *buf) {
  struct __c_segment **slot = __c_shm_slot(id);
  struct __c_segment *s = *slot;
  if (!s) {
    return __c_shm_error(EINVAL);
  }
  if (command == IPC_RMID) {
    if (s->info.shm_nattch) {
      s->info.shm_perm.key = IPC_PRIVATE;
      s->info.shm_perm.mode |= SHM_DEST;
    } else {
      __c_shm_destroy(slot);
    }
    return 0;
  }
  if (command != IPC_STAT && command != IPC_SET) {
    return __c_shm_error(EINVAL);
  }
  if (!buf) {
    return __c_shm_error(EFAULT);
  }
  if (command == IPC_STAT) {
    if (!(s->info.shm_perm.mode & SHM_R)) {
      return __c_shm_error(EACCES);
    }
    *buf = s->info;
  } else {
    if (buf->shm_perm.uid != geteuid() || buf->shm_perm.gid != getegid()) {
      return __c_shm_error(EPERM);
    }
    s->info.shm_perm.mode =
        (s->info.shm_perm.mode & SHM_DEST) | (buf->shm_perm.mode & 0777);
    s->info.shm_ctime = __c_file_time();
  }
  return 0;
}
#endif
