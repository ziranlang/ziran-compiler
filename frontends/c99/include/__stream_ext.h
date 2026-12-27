/* Portable streams are already single-threaded. The unlocked functions
 * operate on exactly the same buffers, position and error flags. */
static inline int getc_unlocked(FILE *f) {
  return getc(f);
}

static inline int fgetc_unlocked(FILE *f) {
  return fgetc(f);
}

static inline int putc_unlocked(int c, FILE *f) {
  return putc(c, f);
}

static inline int fputc_unlocked(int c, FILE *f) {
  return fputc(c, f);
}

static inline int getchar_unlocked(void) {
  return getchar();
}

static inline int putchar_unlocked(int c) {
  return putchar(c);
}

static inline int fputs_unlocked(const char *s, FILE *f) {
  return fputs(s, f);
}

static inline char *fgets_unlocked(char *s, int n, FILE *f) {
  return fgets(s, n, f);
}

static inline int feof_unlocked(FILE *f) {
  return feof(f);
}

static inline int ferror_unlocked(FILE *f) {
  return ferror(f);
}

static inline void clearerr_unlocked(FILE *f) {
  clearerr(f);
}

static inline int fflush_unlocked(FILE *f) {
  return fflush(f);
}

static inline size_t fread_unlocked(void *dst, size_t size, size_t count, FILE *f) {
  return fread(dst, size, count, f);
}

static inline size_t fwrite_unlocked(const void *src, size_t size, size_t count,
                                     FILE *f) {
  return fwrite(src, size, count, f);
}

#include <__ssize.h>

static inline ssize_t getdelim(char **line, size_t *capacity, int delimiter, FILE *f) {
  if (!line || !capacity) {
    errno = EINVAL;
    f->error = 1;
    return -1;
  }
  size_t n = 0;
  for (;;) {
    if (!*line || n + 1 >= *capacity) {
      size_t next = *line && *capacity ? *capacity : 64;
      while (next <= n + 1) {
        if (next > (size_t)INT_MAX / 2) {
          next = (size_t)INT_MAX + 1;
          break;
        }
        next *= 2;
      }
      char *p = realloc(*line, next);
      if (!p) {
        errno = ENOMEM;
        f->error = 1;
        return -1;
      }
      *line = p;
      *capacity = next;
    }
    int c = fgetc(f);
    if (c == EOF) {
      if (!n || ferror(f)) {
        return -1;
      }
      break;
    }
    if (n == INT_MAX) {
      errno = EOVERFLOW;
      f->error = 1;
      return -1;
    }
    (*line)[n++] = (char)c;
    if (c == (unsigned char)delimiter) {
      break;
    }
  }
  (*line)[n] = 0;
  return (ssize_t)n;
}

static inline ssize_t getline(char **line, size_t *capacity, FILE *f) {
  return getdelim(line, capacity, '\n', f);
}

/* long is already 64 bits. fseek rejects offsets outside the image's
 * addressable file range before updating the position. */
typedef long off_t;
typedef long off64_t;
typedef fpos_t fpos64_t;

static inline FILE *tmpfile64(void) {
  return tmpfile();
}

static inline FILE *fopen64(const char *path, const char *mode) {
  return fopen(path, mode);
}

static inline FILE *freopen64(const char *path, const char *mode, FILE *f) {
  return freopen(path, mode, f);
}

static inline int fseeko(FILE *f, off_t offset, int origin) {
  return fseek(f, offset, origin);
}

static inline int fseeko64(FILE *f, off64_t offset, int origin) {
  return fseek(f, offset, origin);
}

static inline off_t ftello(FILE *f) {
  return ftell(f);
}

static inline off64_t ftello64(FILE *f) {
  return ftell(f);
}

static inline int fgetpos64(FILE *f, fpos64_t *pos) {
  return fgetpos(f, pos);
}

static inline int fsetpos64(FILE *f, const fpos64_t *pos) {
  return fsetpos(f, pos);
}

static inline char *__fgets_chk(char *dst, int n, FILE *stream, size_t available) {
  if (n < 0 || (size_t)n > available) {
    abort();
  }
  return fgets(dst, n, stream);
}

static inline size_t __fread_chk(void *data, size_t size, size_t count, FILE *stream,
                                 size_t available) {
  if (size && count > available / size) {
    abort();
  }
  return fread(data, size, count, stream);
}

static inline size_t __fwrite_chk(const void *data, size_t size, size_t count,
                                  FILE *stream, size_t available) {
  if (size && count > available / size) {
    abort();
  }
  return fwrite(data, size, count, stream);
}

static inline int __vsnprintf_chk(char *dst, size_t n, int flags, size_t available,
                                  const char *fmt, va_list args) {
  (void)flags;
  if (n > available) {
    abort();
  }
  return vsnprintf(dst, n, fmt, args);
}

static inline int __vsprintf_chk(char *dst, int flags, size_t available,
                                 const char *fmt, va_list args) {
  int n = __vsnprintf_chk(dst, available, flags, available, fmt, args);
  if (n >= 0 && (size_t)n >= available) {
    abort();
  }
  return n;
}

static inline int __sprintf_chk(char *dst, int flags, size_t available, const char *fmt,
                                ...) {
  va_list args;
  va_start(args, fmt);
  int n = __vsprintf_chk(dst, flags, available, fmt, args);
  va_end(args);
  return n;
}

static inline int __snprintf_chk(char *dst, size_t n, int flags, size_t available,
                                 const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  int result = __vsnprintf_chk(dst, n, flags, available, fmt, args);
  va_end(args);
  return result;
}

static inline int vasprintf(char **result, const char *format, va_list args) {
  va_list measure;
  va_copy(measure, args);
  int length = vsnprintf(NULL, 0, format, measure);
  va_end(measure);
  *result = NULL;
  if (length < 0) {
    return -1;
  }
  size_t size = (size_t)length + 1;
  char *text = malloc(size);
  if (!text) {
    errno = ENOMEM;
    return -1;
  }
  if (vsnprintf(text, size, format, args) != length) {
    free(text);
    return -1;
  }
  *result = text;
  return length;
}

static inline int asprintf(char **result, const char *format, ...) {
  va_list args;
  va_start(args, format);
  int length = vasprintf(result, format, args);
  va_end(args);
  return length;
}

static inline void setbuffer(FILE *f, char *buffer, int size) {
  setvbuf(f, buffer, buffer ? _IOFBF : _IONBF, size);
}

static inline int setlinebuf(FILE *f) {
  return setvbuf(f, NULL, _IOLBF, BUFSIZ);
}

static inline char *fgetln(FILE *f, size_t *length) {
  ssize_t n = getline(&f->line, &f->line_capacity, f);
  *length = n < 0 ? 0 : (size_t)n;
  return n < 0 ? NULL : f->line;
}
