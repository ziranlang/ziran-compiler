#ifndef ZIRAN_FCNTL_H
#define ZIRAN_FCNTL_H

/* File status and creation flags carried by spawn file actions. */
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 64
#define O_EXCL 128
#define O_NOCTTY 256
#define O_TRUNC 512
#define O_APPEND 1024
#define O_NONBLOCK 2048
#define O_CLOEXEC 524288

#endif
