/* Bionic API 35 error names and messages, compared on i686 and x86-64.
 * The Linux errno namespace has reserved slots at 41 and 58. */
static inline const char *__c_error_text(int code, int name) {
  static const char *entries[][2] = {
      {"0", "Success"},
      {"EPERM", "Operation not permitted"},
      {"ENOENT", "No such file or directory"},
      {"ESRCH", "No such process"},
      {"EINTR", "Interrupted system call"},
      {"EIO", "I/O error"},
      {"ENXIO", "No such device or address"},
      {"E2BIG", "Argument list too long"},
      {"ENOEXEC", "Exec format error"},
      {"EBADF", "Bad file descriptor"},
      {"ECHILD", "No child processes"},
      {"EAGAIN", "Try again"},
      {"ENOMEM", "Out of memory"},
      {"EACCES", "Permission denied"},
      {"EFAULT", "Bad address"},
      {"ENOTBLK", "Block device required"},
      {"EBUSY", "Device or resource busy"},
      {"EEXIST", "File exists"},
      {"EXDEV", "Cross-device link"},
      {"ENODEV", "No such device"},
      {"ENOTDIR", "Not a directory"},
      {"EISDIR", "Is a directory"},
      {"EINVAL", "Invalid argument"},
      {"ENFILE", "File table overflow"},
      {"EMFILE", "Too many open files"},
      {"ENOTTY", "Inappropriate ioctl for device"},
      {"ETXTBSY", "Text file busy"},
      {"EFBIG", "File too large"},
      {"ENOSPC", "No space left on device"},
      {"ESPIPE", "Illegal seek"},
      {"EROFS", "Read-only file system"},
      {"EMLINK", "Too many links"},
      {"EPIPE", "Broken pipe"},
      {"EDOM", "Math argument out of domain of func"},
      {"ERANGE", "Math result not representable"},
      {"EDEADLK", "Resource deadlock would occur"},
      {"ENAMETOOLONG", "File name too long"},
      {"ENOLCK", "No record locks available"},
      {"ENOSYS", "Function not implemented"},
      {"ENOTEMPTY", "Directory not empty"},
      {"ELOOP", "Too many symbolic links encountered"},
      {NULL, NULL},
      {"ENOMSG", "No message of desired type"},
      {"EIDRM", "Identifier removed"},
      {"ECHRNG", "Channel number out of range"},
      {"EL2NSYNC", "Level 2 not synchronized"},
      {"EL3HLT", "Level 3 halted"},
      {"EL3RST", "Level 3 reset"},
      {"ELNRNG", "Link number out of range"},
      {"EUNATCH", "Protocol driver not attached"},
      {"ENOCSI", "No CSI structure available"},
      {"EL2HLT", "Level 2 halted"},
      {"EBADE", "Invalid exchange"},
      {"EBADR", "Invalid request descriptor"},
      {"EXFULL", "Exchange full"},
      {"ENOANO", "No anode"},
      {"EBADRQC", "Invalid request code"},
      {"EBADSLT", "Invalid slot"},
      {NULL, NULL},
      {"EBFONT", "Bad font file format"},
      {"ENOSTR", "Device not a stream"},
      {"ENODATA", "No data available"},
      {"ETIME", "Timer expired"},
      {"ENOSR", "Out of streams resources"},
      {"ENONET", "Machine is not on the network"},
      {"ENOPKG", "Package not installed"},
      {"EREMOTE", "Object is remote"},
      {"ENOLINK", "Link has been severed"},
      {"EADV", "Advertise error"},
      {"ESRMNT", "Srmount error"},
      {"ECOMM", "Communication error on send"},
      {"EPROTO", "Protocol error"},
      {"EMULTIHOP", "Multihop attempted"},
      {"EDOTDOT", "RFS specific error"},
      {"EBADMSG", "Not a data message"},
      {"EOVERFLOW", "Value too large for defined data type"},
      {"ENOTUNIQ", "Name not unique on network"},
      {"EBADFD", "File descriptor in bad state"},
      {"EREMCHG", "Remote address changed"},
      {"ELIBACC", "Can not access a needed shared library"},
      {"ELIBBAD", "Accessing a corrupted shared library"},
      {"ELIBSCN", ".lib section in a.out corrupted"},
      {"ELIBMAX", "Attempting to link in too many shared libraries"},
      {"ELIBEXEC", "Cannot exec a shared library directly"},
      {"EILSEQ", "Illegal byte sequence"},
      {"ERESTART", "Interrupted system call should be restarted"},
      {"ESTRPIPE", "Streams pipe error"},
      {"EUSERS", "Too many users"},
      {"ENOTSOCK", "Socket operation on non-socket"},
      {"EDESTADDRREQ", "Destination address required"},
      {"EMSGSIZE", "Message too long"},
      {"EPROTOTYPE", "Protocol wrong type for socket"},
      {"ENOPROTOOPT", "Protocol not available"},
      {"EPROTONOSUPPORT", "Protocol not supported"},
      {"ESOCKTNOSUPPORT", "Socket type not supported"},
      {"EOPNOTSUPP", "Operation not supported on transport endpoint"},
      {"EPFNOSUPPORT", "Protocol family not supported"},
      {"EAFNOSUPPORT", "Address family not supported by protocol"},
      {"EADDRINUSE", "Address already in use"},
      {"EADDRNOTAVAIL", "Cannot assign requested address"},
      {"ENETDOWN", "Network is down"},
      {"ENETUNREACH", "Network is unreachable"},
      {"ENETRESET", "Network dropped connection because of reset"},
      {"ECONNABORTED", "Software caused connection abort"},
      {"ECONNRESET", "Connection reset by peer"},
      {"ENOBUFS", "No buffer space available"},
      {"EISCONN", "Transport endpoint is already connected"},
      {"ENOTCONN", "Transport endpoint is not connected"},
      {"ESHUTDOWN", "Cannot send after transport endpoint shutdown"},
      {"ETOOMANYREFS", "Too many references: cannot splice"},
      {"ETIMEDOUT", "Connection timed out"},
      {"ECONNREFUSED", "Connection refused"},
      {"EHOSTDOWN", "Host is down"},
      {"EHOSTUNREACH", "No route to host"},
      {"EALREADY", "Operation already in progress"},
      {"EINPROGRESS", "Operation now in progress"},
      {"ESTALE", "Stale NFS file handle"},
      {"EUCLEAN", "Structure needs cleaning"},
      {"ENOTNAM", "Not a XENIX named type file"},
      {"ENAVAIL", "No XENIX semaphores available"},
      {"EISNAM", "Is a named type file"},
      {"EREMOTEIO", "Remote I/O error"},
      {"EDQUOT", "Quota exceeded"},
      {"ENOMEDIUM", "No medium found"},
      {"EMEDIUMTYPE", "Wrong medium type"},
      {"ECANCELED", "Operation Canceled"},
      {"ENOKEY", "Required key not available"},
      {"EKEYEXPIRED", "Key has expired"},
      {"EKEYREVOKED", "Key has been revoked"},
      {"EKEYREJECTED", "Key was rejected by service"},
      {"EOWNERDEAD", "Owner died"},
      {"ENOTRECOVERABLE", "State not recoverable"},
      {"ERFKILL", "Operation not possible due to RF-kill"},
      {"EHWPOISON", "Memory page has hardware error"},
  };
  return (unsigned)code < 134 ? entries[code][name ? 0 : 1] : NULL;
}

#include <__signal_names.h>

/* Leave room for the prefix, an int including its sign, and the terminator. */
static inline char *__c_numbered_message(char *end, const char *prefix, int code) {
  unsigned value = code < 0 ? 0U - (unsigned)code : (unsigned)code;
  char *p = end - 1;
  *p = 0;
  do {
    *--p = '0' + value % 10;
    value /= 10;
  } while (value);
  if (code < 0) {
    *--p = '-';
  }
  size_t len = strlen(prefix);
  p -= len;
  memcpy(p, prefix, len);
  return p;
}

static inline char *strerror(int code) {
  const char *text = __c_error_text(code, 0);
  if (text) {
    return (char *)text;
  }
  static char unknown[32];
  return __c_numbered_message(unknown + sizeof(unknown), "Unknown error ", code);
}

static inline char *strsignal(int number) {
  /* Bionic's strsignal excludes the final named signal, SIGSYS (31). */
  if (number > 0 && number < 31) {
    return (char *)sys_siglist[number];
  }
  static char message[32];
  char *end = message + sizeof(message);
  if (number >= SIGRTMIN && number <= SIGRTMAX) {
    return __c_numbered_message(end, "Real-time signal ", number - SIGRTMIN);
  }
  return __c_numbered_message(end, "Unknown signal ", number);
}

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE)
#include <errno.h>

static inline int strerror_r(int code, char *buf, size_t capacity) {
  const char *text = strerror(code);
  size_t length = strlen(text);
  if (capacity) {
    size_t used = length < capacity ? length : capacity - 1;
    memcpy(buf, text, used);
    buf[used] = 0;
  }
  return length < capacity ? 0 : ERANGE;
}
#endif

#ifdef _GNU_SOURCE
#include <__locale.h>

static inline char *strerror_l(int code, locale_t loc) {
  return strerror(code);
}

static inline const char *strerrorname_np(int code) {
  return __c_error_text(code, 1);
}

static inline char *__gnu_strerror_r(int code, char *buf, size_t capacity) {
  strerror_r(code, buf, capacity);
  return buf;
}

#define strerror_r __gnu_strerror_r
#endif
