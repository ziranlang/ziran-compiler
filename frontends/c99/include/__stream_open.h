#ifndef ZIRAN_C99_STREAM_OPEN_H
#define ZIRAN_C99_STREAM_OPEN_H

/* A stream belongs to the image thread. Each successful recursive
 * acquisition must be released separately. */
static inline void flockfile(FILE *f) {
  f->lock_depth++;
}

static inline int ftrylockfile(FILE *f) {
  if (f->lock_depth == UINT_MAX) {
    return EAGAIN;
  }
  flockfile(f);
  return 0;
}

static inline void funlockfile(FILE *f) {
  if (f->lock_depth) {
    f->lock_depth--;
  }
}

typedef int (*__c_cookie_read)(void *, char *, int);
typedef int (*__c_cookie_write)(void *, const char *, int);
typedef long (*__c_cookie_seek)(void *, long, int);
typedef int (*__c_cookie_close)(void *);

static inline FILE *funopen(const void *cookie, __c_cookie_read reader,
                            __c_cookie_write writer, __c_cookie_seek seek,
                            __c_cookie_close release) {
  if (!reader && !writer) {
    errno = EINVAL;
    return NULL;
  }
  FILE *f = calloc(1, sizeof *f);
  if (!f) {
    errno = ENOMEM;
    return NULL;
  }
  if (setvbuf(f, NULL, _IOFBF, BUFSIZ)) {
    free(f);
    errno = ENOMEM;
    return NULL;
  }
  f->cookie = (void *)cookie;
  f->read_bytes = reader;
  f->write_bytes = writer;
  f->seek_bytes = seek;
  f->close_stream = release;
  f->readable = reader != NULL;
  f->writable = writer != NULL;
  return f;
}

static inline FILE *funopen64(const void *cookie, __c_cookie_read reader,
                              __c_cookie_write writer, __c_cookie_seek seek,
                              __c_cookie_close release) {
  return funopen(cookie, reader, writer, seek, release);
}
#endif
