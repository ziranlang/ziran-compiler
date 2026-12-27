#ifndef ZIRAN_ERRNO_H
#define ZIRAN_ERRNO_H
#define EDOM 33
#define ERANGE 34
#define EILSEQ 84
/* Each image links tentative definitions into one shared object. */
int __ziran_errno;
#define errno __ziran_errno

#define ENOMEM 12
#define EINVAL 22
#define EOVERFLOW 75

#define ESRCH 3
#define ENOSPC 28
#define EAFNOSUPPORT 97
#endif
