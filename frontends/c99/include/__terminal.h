#ifndef ZIRAN_C99_TERMINAL_H
#define ZIRAN_C99_TERMINAL_H
#include <__host_info.h>
#include <__identity.h>

/* The image owns the descriptor table. A duplicate shares the same handle,
 * nonblocking state and master lock. Only paths from a live master can be
 * used to open its peer. Never pass a program-supplied path to the host. */
struct __c_terminal {
  zx_value handle;
  char peer[64];
  int master;
};

static inline struct __c_terminal *__c_port(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (d && !d->terminal) {
    errno = ENOTTY;
  }
  return d ? d->terminal : NULL;
}

static inline int __c_port_op(struct __c_terminal *port, int op, int value) {
  if (!port) {
    return -1;
  }
  zx_value result = zxv_call3(zxv_native("host.terminal"), zxv_number(op), port->handle,
                              zxv_number(value));
  if (__c_info_status(result) < 0) {
    return -1;
  }
  return (int)__c_info_field(result, 1);
}

static inline int __c_port_send(struct __c_terminal *port, int op, int action,
                                const void *data, size_t size) {
  if (!port) {
    return -1;
  }
  zx_value args[4] = {zxv_number(op), port->handle, zxv_number(action),
                      zxv_bytes_from(data, size)};
  zx_value result = zxv_call(zxv_native("host.terminal"), zxv_array_from(args, 4));
  if (__c_info_status(result) < 0) {
    return -1;
  }
  return (int)__c_info_field(result, 1);
}

static inline int __c_port_read(struct __c_terminal *port, int op, void *buffer,
                                size_t size) {
  if (!port) {
    return -1;
  }
  zx_value result = zxv_call3(zxv_native("host.terminal"), zxv_number(op), port->handle,
                              zxv_number(size));
  if (__c_info_status(result) < 0) {
    return -1;
  }
  zx_value data = zxv_get(result, zxv_number(1));
  size_t n = (size_t)zxv_length(data);
  if (n > size || (op != 14 && n != size)) {
    return __c_path_error(EIO);
  }
  unsigned char *bytes = buffer;
  for (size_t i = 0; i < n; i++) {
    bytes[i] = (unsigned char)zxv_char_code(data, i);
  }
  return op == 14 ? (int)n : 0;
}

static inline int __c_port_open(struct __c_terminal *master, int flags) {
  int fd = __c_free_fd(0);
  if (fd < 0) {
    return -1;
  }
  struct __c_description *d = calloc(1, sizeof *d);
  if (!d) {
    return __c_path_error(ENOMEM);
  }
  struct __c_terminal *port = calloc(1, sizeof *port);
  if (!port) {
    free(d);
    return __c_path_error(ENOMEM);
  }
  zx_value handle = master ? master->handle : zxv_undefined();
  zx_value result = zxv_call3(zxv_native("host.terminal"), zxv_number(master ? 1 : 0),
                              handle, zxv_number(flags));
  if (__c_info_status(result) < 0) {
    free(port);
    free(d);
    return -1;
  }
  port->handle = zxv_get(result, zxv_number(1));
  port->master = !master;
  zx_value name = zxv_get(result, zxv_number(2));
  for (int i = 0; i < (int)zxv_length(name); i++) {
    port->peer[i] = (char)zxv_char_code(name, i);
  }
  d->terminal = port;
  d->flags = (flags & (O_ACCMODE | O_NONBLOCK | O_APPEND)) | 32768;
  d->references = 1;
  __c_slots[fd].description = d;
  __c_slots[fd].flags = (flags & O_CLOEXEC) ? FD_CLOEXEC : 0;
  return fd;
}

static inline struct __c_terminal *__c_find_master(const char *path) {
  if (strncmp(path, "/dev/pts/", 9)) {
    return NULL;
  }
  for (int i = 0; i < __C_FD_LIMIT; i++) {
    struct __c_description *d = __c_slots[i].description;
    if (d && d->terminal && d->terminal->master && !strcmp(d->terminal->peer, path)) {
      return d->terminal;
    }
  }
  return NULL;
}

static inline int posix_openpt(int flags) {
  return __c_port_open(NULL, flags);
}

static inline int getpt(void) {
  return posix_openpt(O_RDWR | O_NOCTTY);
}

/* Android devpts assigns permissions on creation. grantpt accepts even a
 * closed descriptor, whereas unlockpt issues TIOCSPTLCK. */
static inline int grantpt(int fd) {
  (void)fd;
  return 0;
}

static inline int unlockpt(int fd) {
  return __c_port_op(__c_port(fd), 3, 0);
}

static inline int ptsname_r(int fd, char *out, size_t size) {
  struct __c_terminal *port = __c_port(fd);
  if (!port || !port->master) {
    return errno = ENOTTY;
  }
  size_t n = strlen(port->peer);
  if (size) {
    size_t count = n < size ? n : size - 1;
    memcpy(out, port->peer, count);
    out[count] = 0;
  }
  if (n >= size) {
    return errno = ERANGE;
  }
  return 0;
}

static inline char *ptsname(int fd) {
  static char name[64];
  return ptsname_r(fd, name, sizeof name) ? NULL : name;
}

static inline pid_t tcgetpgrp(int fd) {
  return __c_port_op(__c_port(fd), 12, 0);
}
#endif
