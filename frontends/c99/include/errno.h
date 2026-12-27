#ifndef ZIRAN_ERRNO_H
#define ZIRAN_ERRNO_H
#define EDOM 33
#define ERANGE 34
#define EILSEQ 84
/* Each image links tentative definitions into one shared object. */
int __ziran_errno;
#define errno __ziran_errno

#ifdef _GNU_SOURCE
static inline int *__errno(void) {
  return &__ziran_errno;
}
#endif

#define EIO 5
#define ENXIO 6
#define EINTR 4
#define EAGAIN 11
#define EWOULDBLOCK EAGAIN
#define EMLINK 31
#define EPIPE 32
#define ENODATA 61
#define EFAULT 14
#define EMFILE 24
#define ESPIPE 29
#define EPERM 1
#define EACCES 13
#define EBUSY 16
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EFBIG 27
#define ENAMETOOLONG 36
#define ENOLCK 37
#define ENOSYS 38
#define ENOTEMPTY 39
#define ELOOP 40
#define E2BIG 7
#define EBADF 9
#define ENOMEM 12
#define ENODEV 19
#define ENOTSOCK 88
#define EMSGSIZE 90
#define ENOPROTOOPT 92
#define EPROTONOSUPPORT 93
#define ESOCKTNOSUPPORT 94
#define EADDRINUSE 98
#define EISCONN 106
#define ENOTCONN 107
#define ECONNREFUSED 111
#define EINVAL 22
#define EOVERFLOW 75

#define ENOENT 2
#define ENOMSG 42
#define ESRCH 3
#define ENOSPC 28
#define ENOTTY 25
#define ENOTSUP 95
#define EOPNOTSUPP ENOTSUP
#define EAFNOSUPPORT 97

#define EDEADLK 35
#define ETIMEDOUT 110
#endif
