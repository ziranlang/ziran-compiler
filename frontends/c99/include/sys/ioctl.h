#ifndef ZIRAN_SYS_IOCTL_H
#define ZIRAN_SYS_IOCTL_H

#include <fcntl.h>
#include <net/if.h>
#include <stdarg.h>

#define SIOCGIFMTU 0x8921
#define TIOCSCTTY 0x540e
#define TIOCGWINSZ 0x5413
#define TIOCSWINSZ 0x5414
#define FIONREAD 0x541b
#define TIOCINQ FIONREAD
#define FIONBIO 0x5421
#define FIONCLEX 0x5450
#define FIOCLEX 0x5451

struct winsize {
  unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel;
};

/* Report payload bytes, not the internal capacity charged for empty packets. */
static inline int __c_ioctl_available(struct __c_description *d, int *out) {
  struct __c_endpoint *e = d->endpoint;
  int bytes = 0;
  if (e && e->kind == __C_PIPE) {
    if (e->spawn_io) {
      bytes = (int)e->spawn_io(e, 4, d->flags, NULL, 0);
      if (bytes < 0) {
        return -1;
      }
    } else {
      bytes = (int)e->length;
    }
  } else if (e && e->kind == __C_SOCKET) {
    struct __c_socket *s = e->socket;
    if (s->listening) {
      return __c_path_error(EINVAL);
    }
    for (struct __c_packet *p = s->head; p; p = p->next) {
      bytes += (int)(p->size - p->offset);
      if (s->type == __C_DGRAM) {
        break;
      }
    }
  } else if (e && e->kind == __C_INOTIFY) {
    for (struct __c_notice *n = e->notifications->first; n; n = n->next) {
      bytes += (int)(sizeof(n->event) + n->event.len);
    }
  } else if (d->file && !d->file->directory) {
    bytes = (int)((off64_t)d->file->length - d->offset);
  } else {
    return __c_path_error(ENOTTY);
  }
  if (!out) {
    return __c_path_error(EFAULT);
  }
  *out = bytes;
  return 0;
}

static inline int __ioctl(int fd, unsigned long op, void *arg) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (op == FIOCLEX || op == FIONCLEX) {
    return fcntl(fd, F_SETFD, op == FIOCLEX ? FD_CLOEXEC : 0);
  }
  if (op == FIONREAD || op == FIONBIO) {
    int *value = arg;
    if (op == FIONREAD) {
      return __c_ioctl_available(d, value);
    }
    if (!value) {
      return __c_path_error(EFAULT);
    }
    int flags = *value ? d->flags | O_NONBLOCK : d->flags & ~O_NONBLOCK;
    return fcntl(fd, F_SETFL, flags);
  }
  if (op == SIOCGIFMTU && d->endpoint && d->endpoint->kind == __C_SOCKET) {
    struct ifreq *request = arg;
    if (!request) {
      return __c_path_error(EFAULT);
    }
    unsigned n = 0;
    while (n < IFNAMSIZ - 1 && request->ifr_name[n]) {
      n++;
    }
    zx_value result = zxv_call2(zxv_native("host.interfaces"), zxv_number(4),
                                zxv_bytes_from(request->ifr_name, n));
    if (__c_info_status(result) < 0) {
      return -1;
    }
    request->ifr_mtu = (int)__c_info_field(result, 1);
    return 0;
  }
  if (d->terminal && op == TIOCSCTTY) {
    return __c_port_op(d->terminal, 17, arg != NULL);
  }
  if (d->terminal && (op == TIOCGWINSZ || op == TIOCSWINSZ)) {
    struct winsize *size = arg;
    if (!size) {
      return __c_path_error(EFAULT);
    }
    if (op == TIOCGWINSZ) {
      return __c_port_read(d->terminal, 6, size, sizeof *size);
    }
    return __c_port_send(d->terminal, 7, 0, size, sizeof *size);
  }
  return __c_path_error(ENOTTY);
}

static inline int ioctl(int fd, int op, ...) {
  void *arg = NULL;
  if (op == TIOCSCTTY || op == FIONREAD || op == FIONBIO || op == TIOCGWINSZ ||
      op == TIOCSWINSZ || op == SIOCGIFMTU) {
    va_list args;
    va_start(args, op);
    if (op == TIOCSCTTY) {
      arg = (void *)(intptr_t)va_arg(args, int);
    } else if (op == SIOCGIFMTU) {
      arg = va_arg(args, struct ifreq *);
    } else if (op == FIONREAD || op == FIONBIO) {
      arg = va_arg(args, int *);
    } else {
      arg = va_arg(args, struct winsize *);
    }
    va_end(args);
  }
  return __ioctl(fd, (unsigned int)op, arg);
}
#endif
