#ifndef ZIRAN_C99_ANDROID_HARDWARE_BUFFER_H
#define ZIRAN_C99_ANDROID_HARDWARE_BUFFER_H
#include <android/rect.h>
#include <android/sharedmem.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

enum AHardwareBuffer_Format {
  AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM = 1,
  AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM = 2,
  AHARDWAREBUFFER_FORMAT_R8G8B8_UNORM = 3,
  AHARDWAREBUFFER_FORMAT_R5G6B5_UNORM = 4,
  AHARDWAREBUFFER_FORMAT_R16G16B16A16_FLOAT = 22,
  AHARDWAREBUFFER_FORMAT_BLOB = 0x21,
  AHARDWAREBUFFER_FORMAT_R10G10B10A2_UNORM = 43
};

enum AHardwareBuffer_UsageFlags {
  AHARDWAREBUFFER_USAGE_CPU_READ_NEVER = 0,
  AHARDWAREBUFFER_USAGE_CPU_READ_RARELY = 2,
  AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN = 3,
  AHARDWAREBUFFER_USAGE_CPU_READ_MASK = 15,
  AHARDWAREBUFFER_USAGE_CPU_WRITE_NEVER = 0,
  AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY = 32,
  AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN = 48,
  AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK = 240,
  AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE = 256,
  AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT = 16384
};

typedef struct AHardwareBuffer_Desc {
  uint32_t width, height, layers, format;
  uint64_t usage;
  uint32_t stride, rfu0;
  uint64_t rfu1;
} AHardwareBuffer_Desc;

typedef struct AHardwareBuffer {
  AHardwareBuffer_Desc desc;
  size_t bytes;
  uint64_t id;
  int fd;
  uint32_t refs, locks;
  void *mapping;
  int writing;
} AHardwareBuffer;

static inline int __ahb_pixel_bytes(uint32_t format) {
  switch (format) {
  case AHARDWAREBUFFER_FORMAT_BLOB:
    return 1;
  case AHARDWAREBUFFER_FORMAT_R5G6B5_UNORM:
    return 2;
  case AHARDWAREBUFFER_FORMAT_R8G8B8_UNORM:
    return 3;
  case AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM:
  case AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM:
  case AHARDWAREBUFFER_FORMAT_R10G10B10A2_UNORM:
    return 4;
  case AHARDWAREBUFFER_FORMAT_R16G16B16A16_FLOAT:
    return 8;
  default:
    return 0;
  }
}

static inline int __ahb_cpu_access(uint64_t usage) {
  uint64_t read = usage & AHARDWAREBUFFER_USAGE_CPU_READ_MASK;
  uint64_t write = usage & AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK;
  return usage && usage == (read | write) &&
         (!read || read == AHARDWAREBUFFER_USAGE_CPU_READ_RARELY ||
          read == AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN) &&
         (!write || write == AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY ||
          write == AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN);
}

/* The portable CPU allocator stores one packed layer. GPU and protected
 * allocations need a device provider and are never mapped as ordinary bytes. */
static inline int __ahb_size(const AHardwareBuffer_Desc *d, size_t *size) {
  if (!d->width || !d->height || !d->layers || d->rfu0 || d->rfu1 ||
      (d->format == AHARDWAREBUFFER_FORMAT_BLOB && d->height != 1) ||
      ((d->usage & AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT) &&
       (d->usage & (AHARDWAREBUFFER_USAGE_CPU_READ_MASK |
                    AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK)))) {
    return -EINVAL;
  }
  uint32_t pixel = __ahb_pixel_bytes(d->format);
  if (!pixel || d->layers != 1 || !__ahb_cpu_access(d->usage)) {
    return -ENOTSUP;
  }
  if (d->width > INT_MAX / pixel / d->height) {
    return -ENOMEM;
  }
  *size = (size_t)d->width * pixel * d->height;
  return 0;
}

static inline int __ahb_adopt(const AHardwareBuffer_Desc *d, size_t bytes, int fd,
                              uint64_t id, AHardwareBuffer **out) {
  AHardwareBuffer *b = calloc(1, sizeof(AHardwareBuffer));
  if (!b) {
    close(fd);
    return -ENOMEM;
  }
  b->fd = fd;
  b->id = id;
  b->refs = 1;
  b->bytes = bytes;
  b->desc = *d;
  b->desc.stride = d->width;
  *out = b;
  return 0;
}

static inline int AHardwareBuffer_allocate(const AHardwareBuffer_Desc *d,
                                           AHardwareBuffer **out) {
  if (!d || !out) {
    return -EINVAL;
  }
  *out = NULL;
  size_t bytes;
  int status = __ahb_size(d, &bytes);
  if (status) {
    return status;
  }
  int fd = ASharedMemory_create("AHardwareBuffer", bytes);
  if (fd < 0) {
    return -errno;
  }
  static uint64_t next_id;
  return __ahb_adopt(d, bytes, fd, ++next_id, out);
}

/* Android 9 GraphicBuffer GB01 metadata followed by the allocator's native
 * handle. The packed CPU allocator exports one shared fd and no vendor ints. */
#define __AHB_GB01 0x47423031u

union __ahb_control {
  size_t align;
  unsigned char bytes[CMSG_SPACE(sizeof(int))];
};

static inline int AHardwareBuffer_sendHandleToUnixSocket(const AHardwareBuffer *b,
                                                         int socketFd) {
  if (!b) {
    return -EINVAL;
  }
  const AHardwareBuffer_Desc *d = &b->desc;
  uint32_t words[13] = {__AHB_GB01,
                        d->width,
                        d->height,
                        d->stride,
                        d->format,
                        d->layers,
                        (uint32_t)d->usage,
                        (uint32_t)(b->id >> 32),
                        (uint32_t)b->id,
                        0,
                        1,
                        0,
                        (uint32_t)(d->usage >> 32)};
  struct iovec iov = {words, sizeof words};
  union __ahb_control control = {0};
  struct msghdr msg = {0};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = control.bytes;
  msg.msg_controllen = sizeof control.bytes;
  struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
  c->cmsg_level = SOL_SOCKET;
  c->cmsg_type = SCM_RIGHTS;
  c->cmsg_len = CMSG_LEN(sizeof(int));
  memcpy(CMSG_DATA(c), &b->fd, sizeof(int));
  ssize_t n = sendmsg(socketFd, &msg, MSG_NOSIGNAL);
  if (n < 0) {
    return -errno;
  }
  return n == sizeof words ? 0 : -EIO;
}

static inline int AHardwareBuffer_recvHandleFromUnixSocket(int socketFd,
                                                           AHardwareBuffer **out) {
  if (!out) {
    return -EINVAL;
  }
  *out = NULL;
  uint32_t words[13];
  struct iovec iov = {words, sizeof words};
  union __ahb_control control = {0};
  struct msghdr msg = {0};
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = control.bytes;
  /* CMSG_SPACE can hold a second descriptor on LP64. Limit delivery to
   * one and reject any additional descriptors via MSG_CTRUNC. */
  msg.msg_controllen = CMSG_LEN(sizeof(int));
  ssize_t n = recvmsg(socketFd, &msg, MSG_CMSG_CLOEXEC);
  if (n < 0) {
    return -errno;
  }
  struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
  if (!c || c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS ||
      c->cmsg_len != CMSG_LEN(sizeof(int))) {
    return -EINVAL;
  }
  int fd;
  memcpy(&fd, CMSG_DATA(c), sizeof fd);
  if (n != sizeof words || (msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC)) ||
      words[0] != __AHB_GB01 || words[3] != words[1] || words[9] || words[10] != 1 ||
      words[11]) {
    close(fd);
    return -EINVAL;
  }
  AHardwareBuffer_Desc d = {
      words[1], words[2], words[5], words[4], ((uint64_t)words[12] << 32) | words[6],
      words[3], 0,        0};
  size_t bytes;
  int status = __ahb_size(&d, &bytes);
  if (status || ASharedMemory_getSize(fd) != bytes) {
    close(fd);
    return status ? status : -EINVAL;
  }
  uint64_t id = ((uint64_t)words[7] << 32) | words[8];
  return __ahb_adopt(&d, bytes, fd, id, out);
}

static inline void AHardwareBuffer_acquire(AHardwareBuffer *b) {
  if (b) {
    ++b->refs;
  }
}

static inline void AHardwareBuffer_release(AHardwareBuffer *b) {
  if (b && !--b->refs) {
    if (b->mapping) {
      munmap(b->mapping, b->bytes);
    }
    close(b->fd);
    free(b);
  }
}

static inline void AHardwareBuffer_describe(const AHardwareBuffer *b,
                                            AHardwareBuffer_Desc *out) {
  if (b && out) {
    *out = b->desc;
  }
}

static inline int AHardwareBuffer_lock(AHardwareBuffer *b, uint64_t usage,
                                       int32_t fence, const ARect *r, void **address) {
  if (!b || !address || !__ahb_cpu_access(usage)) {
    return -EINVAL;
  }
  int read = (usage & AHARDWAREBUFFER_USAGE_CPU_READ_MASK) != 0;
  int write = (usage & AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK) != 0;
  if ((read && !(b->desc.usage & AHARDWAREBUFFER_USAGE_CPU_READ_MASK)) ||
      (write && !(b->desc.usage & AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK))) {
    return -EINVAL;
  }
  if (r &&
      (r->left < 0 || r->top < 0 || r->right < r->left || r->bottom < r->top ||
       (uint32_t)r->right > b->desc.width || (uint32_t)r->bottom > b->desc.height)) {
    return -EINVAL;
  }
  if (b->locks && (write || b->writing) &&
      b->desc.format != AHARDWAREBUFFER_FORMAT_BLOB) {
    return -EBUSY;
  }
  if (fence >= 0) {
    struct pollfd p = {fence, POLLIN, 0};
    int rc;
    do {
      rc = poll(&p, 1, -1);
    } while (rc < 0 && errno == EINTR);
    int status = rc < 0 ? -errno : ((p.revents & POLLIN) ? 0 : -EINVAL);
    close(fence);
    if (status) {
      return status;
    }
  }
  if (!b->locks) {
    int prot = 0;
    if (b->desc.usage & AHARDWAREBUFFER_USAGE_CPU_READ_MASK) {
      prot |= PROT_READ;
    }
    if (b->desc.usage & AHARDWAREBUFFER_USAGE_CPU_WRITE_MASK) {
      prot |= PROT_WRITE;
    }
    void *mapping = mmap(NULL, b->bytes, prot, MAP_SHARED, b->fd, 0);
    if (mapping == MAP_FAILED) {
      return -errno;
    }
    b->mapping = mapping;
    b->writing = write;
  }
  ++b->locks;
  *address = b->mapping;
  return 0;
}

static inline int AHardwareBuffer_unlock(AHardwareBuffer *b, int32_t *fence) {
  if (!b || !b->locks) {
    return -EINVAL;
  }
  if (b->locks == 1) {
    if (munmap(b->mapping, b->bytes)) {
      return -errno;
    }
    b->mapping = NULL;
    b->writing = 0;
  }
  --b->locks;
  /* Shared CPU writes are visible when unlock returns. */
  if (fence) {
    *fence = -1;
  }
  return 0;
}
#endif
