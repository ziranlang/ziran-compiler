#ifndef ZIRAN_STDIO_H
#define ZIRAN_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define EOF (-1)
#define BUFSIZ 4096
#define FOPEN_MAX 16
#define FILENAME_MAX 4096
#define L_tmpnam 24
#define TMP_MAX 2147483647
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

typedef long fpos_t;

#include "__filesystem.h"

#define L_ctermid 1024
char __c_terminal_path[L_ctermid];

static inline char *ctermid(char *name) {
  return strcpy(name ? name : __c_terminal_path, "/dev/tty");
}

unsigned __c_temp_serial;

typedef struct __c_stream_state {
  int channel, orientation, eof, error;
  __c_file *file;
  size_t position;
  int pushed, has_pushback, readable, writable, append, permanent, dirty;
  struct __c_stream_state *next_buffered;
  unsigned char *buffer;
  size_t buffered, capacity;
  int owns_buffer, line_buffered, direction, caller_locking;
  size_t read_index, read_count, line_capacity;
  char *line;
  int fixed, borrowed;
  unsigned lock_depth;
  int descriptor;
  void *cookie;
  int (*read_bytes)(void *, char *, int);
  int (*write_bytes)(void *, const char *, int);
  long (*seek_bytes)(void *, long, int);
  int (*close_stream)(void *);
  char **publish_bytes;
  wchar_t **publish_wide;
  size_t *publish_length;
} FILE;

/* A stream may be opened, flushed and closed by different C units. */
FILE *__c_buffered_streams;
int __c_flush_registered;

/* The legacy Bionic stream array and the public handles alias the same
 * state, including pushback and the caller's locking policy. */
static FILE __sF[3] = {{.channel = 1, .permanent = 1},
                       {.channel = 2, .permanent = 1},
                       {.channel = 3, .permanent = 1}};
#define stdin (&__sF[0])
#define stdout (&__sF[1])
#define stderr (&__sF[2])
int __zxv_c_stream(int channel, int byte);

static inline char *tmpnam(char *buffer) {
  static char name[L_tmpnam];
  if (!buffer) {
    buffer = name;
  }
  do {
    if (__c_temp_serial == TMP_MAX) {
      return NULL;
    }
    unsigned value = ++__c_temp_serial;
    memcpy(buffer, "tmp-", 4);
    int i = 4;
    do {
      buffer[i++] = '0' + value % 10;
      value /= 10;
    } while (value);
    buffer[i] = 0;
  } while (__c_stat(buffer));
  return buffer;
}

static inline FILE *tmpfile(void) {
  FILE *f = calloc(1, sizeof(FILE));
  if (!f) {
    return NULL;
  }
  f->file = calloc(1, sizeof(__c_file));
  if (!f->file) {
    free(f);
    return NULL;
  }
  __c_record_owner(f->file);
  f->file->handles = 1;
  f->readable = f->writable = 1;
  return f;
}

static inline FILE *__c_open(const char *path, const char *mode, FILE *f) {
  int operation = *mode++, binary = 0, update = 0;
  if (operation != 'r' && operation != 'w' && operation != 'a') {
    return NULL;
  }
  while (*mode) {
    if (*mode == 'b' && !binary) {
      binary = 1;
    } else if (*mode == '+' && !update) {
      update = 1;
    } else {
      return NULL;
    }
    mode++;
  }
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, 1)) {
    return NULL;
  }
  __c_file *file = __c_inode(__c_at(name));
  if (!file && operation == 'r') {
    errno = ENOENT;
    return NULL;
  }
  if (!file) {
    file = __c_create(name, 0);
  }
  if (!file || file->directory) {
    return NULL;
  }
  if (__c_is_fifo(file)) {
    errno = ENOTSUP;
    return NULL;
  }
  if (operation == 'w') {
    if (file->truncate_spans) {
      file->truncate_spans(file, 0);
    }
    file->length = 0;
    file->modified = file->changed = __c_file_time();
    file->modified_ns = 0;
  }
  if (operation == 'r' || update) {
    file->accessed = __c_file_time();
    file->accessed_ns = 0;
  }
  __c_file_event(file, name, __C_IN_OPEN, 0);
  file->handles++;
  f->file = file;
  f->readable = update || operation == 'r';
  f->writable = update || operation != 'r';
  f->append = operation == 'a';
  if (f->append && !update) {
    f->position = file->length;
  }
  return f;
}

static inline FILE *fopen(const char *path, const char *mode) {
  FILE *f = calloc(1, sizeof(FILE));
  if (f && !__c_open(path, mode, f)) {
    free(f);
    return NULL;
  }
  return f;
}

#include <__memstream.h>
#include <__stream_hooks.h>

/* Make room for END bytes and fill a gap that seeking past the end left. */
static inline int __c_extend(FILE *f, size_t end) {
  if (end > f->file->capacity) {
    size_t cap = f->file->capacity ? f->file->capacity : 64;
    while (cap < end) {
      if (cap > (size_t)-1 / 2) {
        return EOF;
      }
      cap *= 2;
    }
    unsigned char *data = realloc(f->file->data, cap);
    if (!data) {
      return EOF;
    }
    f->file->data = data;
    f->file->capacity = cap;
  }
  if (f->file->length < f->position) {
    memset(f->file->data + f->file->length, 0, f->position - f->file->length);
    f->file->length = f->position;
  }
  return 0;
}

static inline int __c_send_byte(FILE *f, unsigned char c) {
  if (f->channel) {
    if (f->channel < 2 || __zxv_c_stream(f->channel - 1, c) == EOF) {
      f->error = 1;
      return EOF;
    }
    return c;
  }
  if (!f->writable) {
    f->error = 1;
    return EOF;
  }
  if (f->write_bytes) {
    return __c_hook_write(f, &c, 1) == EOF ? EOF : c;
  }
  if (f->fixed || f->publish_length) {
    return __c_memory_write(f, &c, 1) == EOF ? EOF : c;
  }
  if (f->append) {
    f->position = f->file->length;
  }
  if (f->position == (size_t)-1 || __c_extend(f, f->position + 1)) {
    f->error = 1;
    return EOF;
  }
  f->file->data[f->position++] = c;
  f->dirty = 1;
  if (f->file->length < f->position) {
    f->file->length = f->position;
  }
  return c;
}

static inline int fflush(FILE *f) {
  if (!f) {
    int first = fflush(stdout);
    int failed = fflush(stderr) || first;
    for (FILE *p = __c_buffered_streams; p; p = p->next_buffered) {
      if (p != stdout && p != stderr && p->buffered && fflush(p)) {
        failed = 1;
      }
    }
    return failed ? EOF : 0;
  }
  f->read_index = f->read_count = 0;
  size_t pending = f->buffered;
  f->buffered = 0;
  if (f->write_bytes && pending) {
    return __c_hook_write(f, f->buffer, pending);
  }
  if (f->fixed || f->publish_length) {
    return __c_memory_write(f, f->buffer, pending);
  }
  for (size_t i = 0; i < pending; i++) {
    if (__c_send_byte(f, f->buffer[i]) == EOF) {
      return EOF;
    }
  }
  if (f->dirty && f->file) {
    f->file->modified = f->file->changed = __c_file_time();
    f->file->modified_ns = 0;
    __c_file_event(f->file, f->file->name, __C_IN_MODIFY, 0);
    f->dirty = 0;
  }
  if (f->channel > 1 && __zxv_c_stream(f->channel - 1, EOF)) {
    f->error = 1;
    return EOF;
  }
  return 0;
}

static inline void __c_release_buffer(FILE *f) {
  if (!f->buffer) {
    return;
  }
  FILE **link = &__c_buffered_streams;
  while (*link && *link != f) {
    link = &(*link)->next_buffered;
  }
  if (*link) {
    *link = f->next_buffered;
  }
  if (f->owns_buffer) {
    free(f->buffer);
  }
  f->buffer = NULL;
  f->capacity = f->line_buffered = 0;
  f->read_index = f->read_count = 0;
  f->owns_buffer = 0;
}

static inline void __c_flush_at_exit(void) {
  fflush(NULL);
}

static inline int __c_detach(FILE *f) {
  int status = fflush(f);
  free(f->line);
  __c_release_buffer(f);
  if (f->close_stream && f->close_stream(f->cookie)) {
    status = EOF;
  }
  if (f->file) {
    if (f->borrowed || f->publish_length) {
      f->file->data = NULL;
    }
    __c_file_event(f->file, f->file->name,
                   f->writable ? __C_IN_CLOSE_WRITE : __C_IN_CLOSE_NOWRITE, 0);
    f->file->handles--;
    __c_dispose(f->file);
    f->file = NULL;
  }
  f->channel = -1;
  return status;
}

static inline int fclose(FILE *f) {
  int status = __c_detach(f);
  if (!f->permanent) {
    free(f);
  }
  return status;
}

static inline FILE *freopen(const char *path, const char *mode, FILE *f) {
  int permanent = f->permanent;
  __c_detach(f);
  memset(f, 0, sizeof(FILE));
  f->permanent = permanent;
  if (!path || !__c_open(path, mode, f)) {
    f->channel = -1;
    if (!permanent) {
      free(f);
    }
    return NULL;
  }
  return f;
}

static inline int setvbuf(FILE *f, char *buffer, int mode, size_t size) {
  if (f->channel < 0 || (mode != _IONBF && mode != _IOFBF && mode != _IOLBF)) {
    return -1;
  }
  if (f->buffered && fflush(f)) {
    return -1;
  }
  if (mode == _IONBF) {
    __c_release_buffer(f);
    f->capacity = 1;
    return 0;
  }
  if (!size) {
    if (buffer) {
      return -1;
    }
    size = BUFSIZ;
  }
  if (!__c_flush_registered) {
    if (atexit(__c_flush_at_exit)) {
      return -1;
    }
    __c_flush_registered = 1;
  }
  unsigned char *data = buffer ? (unsigned char *)buffer : malloc(size);
  if (!data) {
    return -1;
  }
  __c_release_buffer(f);
  f->buffer = data;
  f->owns_buffer = !buffer;
  f->capacity = size;
  f->line_buffered = mode == _IOLBF;
  f->next_buffered = __c_buffered_streams;
  __c_buffered_streams = f;
  return 0;
}

static inline void setbuf(FILE *f, char *buffer) {
  setvbuf(f, buffer, buffer ? _IOFBF : _IONBF, BUFSIZ);
}

static inline void clearerr(FILE *f) {
  f->error = 0;
  f->eof = 0;
}

static inline int ferror(FILE *f) {
  return f->error;
}

static inline int feof(FILE *f) {
  return f->eof;
}

static inline int __c_orient(FILE *f, int mode) {
  if (!f->orientation && mode) {
    f->orientation = mode > 0 ? 1 : -1;
  }
  return f->orientation;
}

static inline int __c_write_byte(FILE *f, unsigned char c) {
  f->direction = 1;
  if (!f->buffer) {
    return __c_send_byte(f, c);
  }
  if (f->channel < 0 || f->channel == 1 || (!f->channel && !f->writable)) {
    f->error = 1;
    return EOF;
  }
  f->buffer[f->buffered++] = c;
  if (f->buffered == f->capacity || (f->line_buffered && c == '\n')) {
    if (fflush(f)) {
      return EOF;
    }
  }
  return c;
}

static inline int __c_read_byte(FILE *f) {
  f->direction = -1;
  if (f->eof) {
    return EOF;
  }
  if (f->channel == 1) {
    int c = __zxv_c_stream(0, 0);
    f->eof = c == EOF;
    return c;
  }
  if (f->channel || !f->readable) {
    f->error = 1;
    return EOF;
  }
  if (f->read_bytes) {
    unsigned char byte;
    int n = f->read_bytes(f->cookie, (char *)&byte, 1);
    if (n == 1) {
      return byte;
    }
    if (n < 0) {
      f->error = 1;
    } else {
      f->eof = 1;
    }
    return EOF;
  }
  if (f->position >= f->file->length) {
    f->eof = 1;
    return EOF;
  }
  if (!f->buffer) {
    __c_file_event(f->file, f->file->name, __C_IN_ACCESS, 0);
    return f->file->data[f->position++];
  }
  if (f->read_index == f->read_count) {
    size_t left = f->file->length - f->position;
    f->read_count = left < f->capacity ? left : f->capacity;
    f->read_index = 0;
    __c_file_event(f->file, f->file->name, __C_IN_ACCESS, 0);
    memcpy(f->buffer, f->file->data + f->position, f->read_count);
  }
  f->position++;
  return f->buffer[f->read_index++];
}

static inline int __c_pushback(int c, FILE *f) {
  if (c == EOF || f->has_pushback) {
    return EOF;
  }
  f->has_pushback = 1;
  f->eof = 0;
  f->pushed = c;
  return c;
}

static inline int fputc(int c, FILE *f) {
  return __c_orient(f, -1) < 0 ? __c_write_byte(f, c) : EOF;
}

static inline int fgetc(FILE *f) {
  if (__c_orient(f, -1) > 0) {
    return EOF;
  }
  if (f->has_pushback) {
    f->has_pushback = 0;
    return f->pushed;
  }
  return __c_read_byte(f);
}

static inline int ungetc(int c, FILE *f) {
  return c == EOF || __c_orient(f, -1) > 0 ? EOF : __c_pushback((unsigned char)c, f);
}

static inline int getc(FILE *f) {
  return fgetc(f);
}

static inline int putc(int c, FILE *f) {
  return fputc(c, f);
}

static inline int getchar(void) {
  return fgetc(stdin);
}

static inline int putchar(int c) {
  return fputc(c, stdout);
}

static inline int fputs(const char *s, FILE *f) {
  while (*s) {
    if (fputc(*s++, f) == EOF) {
      return EOF;
    }
  }
  return 0;
}

static inline int puts(const char *s) {
  return fputs(s, stdout) == EOF ? EOF : putchar('\n');
}

static inline char *fgets(char *s, int n, FILE *f) {
  if (n <= 0) {
    return NULL;
  }
  int count = 0;
  while (count < n - 1) {
    int c = fgetc(f);
    if (c == EOF) {
      if (!count || ferror(f)) {
        return NULL;
      }
      break;
    }
    s[count++] = c;
    if (c == '\n') {
      break;
    }
  }
  s[count] = 0;
  return s;
}

/* Obsolescent C99 function. Callers should use fgets to bound input. */
static inline char *gets(char *s) {
  char *p = s;
  int c;
  while ((c = getchar()) != EOF && c != '\n') {
    *p++ = c;
  }
  if (c == EOF && (p == s || ferror(stdin))) {
    return NULL;
  }
  *p = 0;
  return s;
}

/* Copy what an unbuffered plain file holds at the position in one step. The
 * callers move the rest byte by byte, which also reports the end and errors. */
static inline size_t __c_read_block(FILE *f, unsigned char *out, size_t n) {
  if (f->channel || f->buffer || f->read_bytes || f->has_pushback || f->eof ||
      !f->readable || f->position >= f->file->length || __c_orient(f, -1) > 0) {
    return 0;
  }
  size_t left = f->file->length - f->position;
  n = n < left ? n : left;
  f->direction = -1;
  __c_file_event(f->file, f->file->name, __C_IN_ACCESS, 0);
  memcpy(out, f->file->data + f->position, n);
  f->position += n;
  return n;
}

static inline size_t __c_write_block(FILE *f, const unsigned char *in, size_t n) {
  if (f->channel || f->buffer || f->write_bytes || f->fixed || f->publish_length ||
      !f->writable || __c_orient(f, -1) > 0) {
    return 0;
  }
  if (f->append) {
    f->position = f->file->length;
  }
  if (n > (size_t)-1 - f->position || __c_extend(f, f->position + n)) {
    return 0;
  }
  f->direction = 1;
  memcpy(f->file->data + f->position, in, n);
  f->position += n;
  f->dirty = 1;
  if (f->file->length < f->position) {
    f->file->length = f->position;
  }
  return n;
}

static inline size_t fread(void *dest, size_t size, size_t count, FILE *f) {
  unsigned char *out = dest;
  if (!size || !count) {
    return 0;
  }
  size_t total = count > (size_t)-1 / size ? (size_t)-1 : size * count;
  for (size_t at = __c_read_block(f, out, total); at < total; at++) {
    int c = fgetc(f);
    if (c == EOF) {
      return at / size;
    }
    out[at] = c;
  }
  return count;
}

static inline size_t fwrite(const void *src, size_t size, size_t count, FILE *f) {
  const unsigned char *in = src;
  if (!size || !count) {
    return 0;
  }
  size_t total = count > (size_t)-1 / size ? (size_t)-1 : size * count;
  for (size_t at = __c_write_block(f, in, total); at < total; at++) {
    if (fputc(in[at], f) == EOF) {
      return at / size;
    }
  }
  return count;
}

static inline long ftell(FILE *f) {
  if (f->channel) {
    return -1L;
  }
  if (f->read_bytes || f->write_bytes) {
    if (!f->seek_bytes) {
      errno = ESPIPE;
      return -1;
    }
    long at = f->seek_bytes(f->cookie, 0, SEEK_CUR);
    return at < 0 ? -1 : at + f->buffered - f->has_pushback;
  }
  long base = f->append && f->buffered ? f->file->length : f->position;
  return base + f->buffered - f->has_pushback;
}

static inline int fseek(FILE *f, long offset, int origin) {
  if (f->channel || (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END)) {
    return -1;
  }
  if (f->buffered && fflush(f)) {
    return -1;
  }
  if (f->read_bytes || f->write_bytes) {
    if (!f->seek_bytes) {
      errno = ESPIPE;
      return -1;
    }
    if (origin == SEEK_CUR && f->has_pushback) {
      if (offset == LONG_MIN) {
        errno = EINVAL;
        return -1;
      }
      offset--;
    }
    if (f->seek_bytes(f->cookie, offset, origin) < 0) {
      return -1;
    }
    f->has_pushback = 0;
    f->eof = 0;
    return 0;
  }
  long base = origin == SEEK_CUR   ? ftell(f)
              : origin == SEEK_END ? (long)f->file->length
                                   : 0L;
  if (offset < -base || offset > (long)((size_t)-1) - base ||
      (f->fixed && base + offset > f->file->capacity)) {
    errno = EINVAL;
    return -1;
  }
  f->read_index = f->read_count = 0;
  f->position = base + offset;
  if (f->publish_length) {
    __c_memory_publish(f);
  }
  f->has_pushback = 0;
  f->eof = 0;
  return 0;
}

static inline void rewind(FILE *f) {
  fseek(f, 0, SEEK_SET);
  clearerr(f);
}

static inline int fgetpos(FILE *f, fpos_t *pos) {
  *pos = ftell(f);
  return *pos < 0 ? -1 : 0;
}

static inline int fsetpos(FILE *f, const fpos_t *pos) {
  return fseek(f, *pos, SEEK_SET);
}

static inline void perror(const char *s) {
  int code = errno;
  if (s && *s) {
    fputs(s, stderr);
    fputs(": ", stderr);
  }
  fputs(strerror(code), stderr);
  fputc('\n', stderr);
}

#define __unit char
#define __fmt(name) name
#define __read fgetc
#define __write fputc
#define __unread ungetc
#define __wide_format 0
#include <__format.h>

/* Selected only when all reachable printf formats are known to use simple
 * conversions. Share stream errors, byte counts and digits with __print. */
static inline int __c_printf_plain(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int count = 0;
  while (*fmt) {
    int ch = *fmt++;
    if (ch == '%') {
      ch = *fmt++;
      if (ch == 's') {
        const char *text = va_arg(ap, const char *);
        while (*text) {
          if (__emit(stdout, NULL, 0, &count, *text++)) {
            goto error;
          }
        }
        continue;
      }
      if (ch == 'c') {
        ch = va_arg(ap, int);
      } else if (ch != '%') {
        unsigned value;
        if (ch == 'd' || ch == 'i') {
          int n = va_arg(ap, int);
          if (n < 0 && __emit(stdout, NULL, 0, &count, '-')) {
            goto error;
          }
          value = n < 0 ? 0u - (unsigned)n : (unsigned)n;
        } else {
          value = va_arg(ap, unsigned);
        }
        char digits[65];
        int length = __integer_digits(digits, value, ch);
        for (int i = 65 - length; i < 65; i++) {
          if (__emit(stdout, NULL, 0, &count, digits[i])) {
            goto error;
          }
        }
        continue;
      }
    }
    if (__emit(stdout, NULL, 0, &count, ch)) {
      goto error;
    }
  }
  va_end(ap);
  return count;
error:
  va_end(ap);
  return -1;
}

/* When no handle to the standard streams is reachable, only subsequent
 * reads can observe EOF. Keep that indicator even for an interactive host. */
static inline int __c_getchar_direct(void) {
  static int ended;
  if (ended) {
    return EOF;
  }
  int c = __zxv_c_stream(0, 0);
  if (c == EOF) {
    ended = 1;
  }
  return c;
}

/* printf, puts and putchar for a unit that never touches the stdout object any
 * other way. Its orientation, error flag and file are then unobservable. */
static inline int __c_putchar_direct(int c) {
  c = (unsigned char)c;
  return __zxv_c_stream(1, c) == EOF ? EOF : c;
}

static inline int __c_puts_direct(const char *s) {
  while (*s) {
    if (__c_putchar_direct(*s++) == EOF) {
      return EOF;
    }
  }
  return __c_putchar_direct('\n');
}

/* The pieces of a printf statement whose format is known. */
static inline void __c_print_text(const char *s) {
  while (*s) {
    __c_putchar_direct(*s++);
  }
}

static inline void __c_print_unsigned(unsigned value, unsigned base, int letter) {
  unsigned place = 1;
  while (value / place >= base) {
    place *= base;
  }
  do {
    unsigned digit = value / place % base;
    __c_putchar_direct(digit + (digit < 10 ? '0' : letter - 10));
    place /= base;
  } while (place);
}

static inline void __c_print_int(int value) {
  unsigned size = value;
  if (value < 0) {
    __c_putchar_direct('-');
    size = 0u - size;
  }
  __c_print_unsigned(size, 10, 0);
}

static inline int __c_printf_direct(const char *fmt, ...) {
  /* A sign with ten digits, or eleven octal digits, and the end. */
  char buffer[12];
  int count = 0;
  va_list ap;
  va_start(ap, fmt);
  while (*fmt) {
    const char *text = buffer;
    int ch = *fmt++, single = 1;
    if (ch == '%') {
      ch = *fmt++;
      if (ch == 'c') {
        ch = va_arg(ap, int);
      } else if (ch == 's') {
        text = va_arg(ap, const char *);
        single = 0;
      } else if (ch != '%') {
        unsigned value = va_arg(ap, unsigned);
        unsigned base = ch == 'o' ? 8 : ch == 'x' || ch == 'X' ? 16 : 10;
        int negative = (ch == 'd' || ch == 'i') && (int)value < 0;
        char *digits = buffer + 11;
        *digits = 0;
        if (negative) {
          value = 0u - value;
        }
        do {
          unsigned digit = value % base;
          *--digits = digit + (digit < 10 ? '0' : ch == 'X' ? 'A' - 10 : 'a' - 10);
          value /= base;
        } while (value);
        if (negative) {
          *--digits = '-';
        }
        text = digits;
        single = 0;
      }
    }
    if (single) {
      buffer[0] = ch;
      buffer[1] = 0;
    }
    while (single || *text) {
      if (count == INT_MAX || __c_putchar_direct(*text++) == EOF) {
        va_end(ap);
        return -1;
      }
      count++;
      single = 0;
    }
  }
  va_end(ap);
  return count;
}

static inline int vfprintf(FILE *file, const char *fmt, va_list ap) {
  return __print(file, NULL, 0, fmt, ap);
}

static inline int fprintf(FILE *file, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vfprintf(file, fmt, ap);
  va_end(ap);
  return result;
}

static inline int vprintf(const char *fmt, va_list ap) {
  return __print(stdout, NULL, 0, fmt, ap);
}

static inline int printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vprintf(fmt, ap);
  va_end(ap);
  return result;
}

static inline int vsprintf(char *buffer, const char *fmt, va_list ap) {
  return __print(NULL, buffer, (size_t)-1, fmt, ap);
}

static inline int sprintf(char *buffer, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vsprintf(buffer, fmt, ap);
  va_end(ap);
  return result;
}

static inline int vsnprintf(char *buffer, size_t size, const char *fmt, va_list ap) {
  return __print(NULL, buffer, size, fmt, ap);
}

static inline int snprintf(char *buffer, size_t size, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vsnprintf(buffer, size, fmt, ap);
  va_end(ap);
  return result;
}

static inline int vfscanf(FILE *file, const char *fmt, va_list ap) {
  return __scan(file, NULL, fmt, ap);
}

static inline int fscanf(FILE *file, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vfscanf(file, fmt, ap);
  va_end(ap);
  return result;
}

static inline int vscanf(const char *fmt, va_list ap) {
  return __scan(stdin, NULL, fmt, ap);
}

static inline int scanf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vscanf(fmt, ap);
  va_end(ap);
  return result;
}

static inline int vsscanf(const char *buffer, const char *fmt, va_list ap) {
  return __scan(NULL, buffer, fmt, ap);
}

static inline int sscanf(const char *buffer, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = vsscanf(buffer, fmt, ap);
  va_end(ap);
  return result;
}

static inline int fpurge(FILE *f) {
  if (f->channel < 0) {
    errno = EBADF;
    return -1;
  }
  f->position += f->read_count - f->read_index;
  f->read_index = f->read_count = f->buffered = 0;
  f->has_pushback = 0;
  return 0;
}

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE) || defined(_XOPEN_SOURCE)
#include <__memstream_open.h>
#include <__stream_open.h>
#endif
#ifdef _GNU_SOURCE
#include <__stream_ext.h>
#endif
#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE) || defined(_XOPEN_SOURCE)
#include <fcntl.h>
#endif
#endif
