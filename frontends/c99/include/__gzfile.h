#ifndef ZIRAN_C_GZFILE_H
#define ZIRAN_C_GZFILE_H
#include <fcntl.h>
#include <unistd.h>
#include <stdarg.h>
#define Z_NO_FLUSH 0
#define Z_PARTIAL_FLUSH 1
#define Z_SYNC_FLUSH 2
#define Z_FULL_FLUSH 3
#define Z_FINISH 4
#define Z_BLOCK 5
#define Z_DEFAULT_STRATEGY 0
#define Z_FILTERED 1
#define Z_HUFFMAN_ONLY 2
#define Z_RLE 3
#define Z_FIXED 4

typedef void *voidp;
typedef const void *voidpc;

typedef struct gzFile_s {
  int fd, writing, direct, level, strategy, error, eof, started;
  size_t buffer, size, pos, pending, allocated;
  Bytef *data, *pushed;
  size_t push_count;
  off64_t start;
  unsigned crc, member_size;
  int member;
} *gzFile;

static inline int __c_gz_mode(const char *mode) {
  if (!mode || strchr(mode, '+')) {
    return -1;
  }
  if (strchr(mode, 'r')) {
    return strchr(mode, 'T') ? -1 : O_RDONLY;
  }
  if (!strchr(mode, 'w') && !strchr(mode, 'a')) {
    return -1;
  }
  return O_WRONLY | O_CREAT | (strchr(mode, 'a') ? O_APPEND : O_TRUNC) |
         (strchr(mode, 'x') ? O_EXCL : 0) | (strchr(mode, 'e') ? O_CLOEXEC : 0);
}

static inline gzFile gzdopen(int fd, const char *mode) {
  int flags = __c_gz_mode(mode);
  if (fd < 0 || flags < 0) {
    return NULL;
  }
  gzFile f = calloc(1, sizeof *f);
  if (!f) {
    return NULL;
  }
  f->fd = fd;
  f->writing = (flags & O_WRONLY) != 0;
  f->direct = strchr(mode, 'T') != NULL;
  f->level = Z_DEFAULT_COMPRESSION;
  f->buffer = 8192;
  for (; *mode; mode++) {
    if (*mode >= '0' && *mode <= '9') {
      f->level = *mode - '0';
    }
    if (*mode == 'f') {
      f->strategy = Z_FILTERED;
    }
    if (*mode == 'h') {
      f->strategy = Z_HUFFMAN_ONLY;
    }
    if (*mode == 'R') {
      f->strategy = Z_RLE;
    }
    if (*mode == 'F') {
      f->strategy = Z_FIXED;
    }
  }
  f->start = lseek(fd, 0, (flags & O_APPEND) ? SEEK_END : SEEK_CUR);
  return f;
}

static inline gzFile gzopen(const char *path, const char *mode) {
  int flags = __c_gz_mode(mode);
  if (!path || flags < 0) {
    return NULL;
  }
  int fd = open(path, flags, 0666);
  if (fd < 0) {
    return NULL;
  }
  gzFile f = gzdopen(fd, mode);
  if (!f) {
    close(fd);
  }
  return f;
}

static inline gzFile gzopen64(const char *path, const char *mode) {
  return gzopen(path, mode);
}

static inline int gzbuffer(gzFile f, unsigned size) {
  if (!f || f->started || size > UINT_MAX / 2) {
    return -1;
  }
  f->buffer = size < 2 ? 2 : size;
  return 0;
}

static inline const char *gzerror(gzFile f, int *code) {
  if (!f) {
    return NULL;
  }
  if (code) {
    *code = f->error;
  }
  return zError(f->error);
}

static inline void gzclearerr(gzFile f) {
  if (f) {
    f->error = 0;
    f->eof = 0;
  }
}

static inline int gzeof(gzFile f) {
  return f && !f->writing && f->eof;
}

static inline z_off64_t gztell64(gzFile f) {
  return f ? (z_off64_t)(f->pos + f->pending) - (z_off64_t)f->push_count : -1;
}

static inline z_off_t gztell(gzFile f) {
  return gztell64(f);
}

static inline z_off64_t gzoffset64(gzFile f) {
  return f ? lseek(f->fd, 0, SEEK_CUR) : -1;
}

static inline z_off_t gzoffset(gzFile f) {
  return gzoffset64(f);
}

static inline int __c_gz_reserve(gzFile f, size_t n) {
  if (n <= f->allocated) {
    return 1;
  }
  if (n > INT_MAX) {
    f->error = Z_MEM_ERROR;
    return 0;
  }
  size_t cap = n > INT_MAX / 2 ? n : 2 * n;
  Bytef *bytes = realloc(f->data, cap);
  if (!bytes) {
    f->error = Z_MEM_ERROR;
    return 0;
  }
  f->data = bytes;
  f->allocated = cap;
  return 1;
}

/* The image filesystem stores complete files. Read the descriptor from its
 * original position and retain decoded bytes for uncompressed seeks. */
static inline int __c_gz_load(gzFile f) {
  if (f->started) {
    return !f->error;
  }
  f->started = 1;
  for (;;) {
    if (!__c_gz_reserve(f, f->size + f->buffer)) {
      return 0;
    }
    ssize_t got = read(f->fd, f->data + f->size, f->buffer);
    if (got < 0) {
      f->error = Z_ERRNO;
      return 0;
    }
    f->size += got;
    if ((size_t)got < f->buffer) {
      break;
    }
  }
  f->direct = f->size < 2 || f->data[0] != 31 || f->data[1] != 139;
  if (f->direct) {
    return 1;
  }
  size_t size = 0;
  ZcStatus status;
  Bytef *decoded = zc_gunzip(f->data, f->size, INT_MAX, &size, &status);
  free(f->data);
  f->data = decoded;
  f->size = f->allocated = size;
  if (!decoded) {
    f->error = status == ZC_MEMORY      ? Z_MEM_ERROR
               : status == ZC_TRUNCATED ? Z_BUF_ERROR
                                        : Z_DATA_ERROR;
    return 0;
  }
  return 1;
}

static inline int gzdirect(gzFile f) {
  if (!f) {
    return 0;
  }
  if (!f->writing) {
    __c_gz_load(f);
  }
  return f->direct;
}

static inline int gzread(gzFile f, voidp buf, unsigned count) {
  if (!f || f->writing || count > INT_MAX || !__c_gz_load(f)) {
    return -1;
  }
  if (!count) {
    return 0;
  }
  f->pending = 0;
  Bytef *out = buf;
  unsigned pushed = 0;
  while (f->push_count && count) {
    out[pushed++] = f->pushed[--f->push_count];
    count--;
  }
  if (count > f->size - f->pos) {
    count = f->size - f->pos;
    f->eof = 1;
  }
  if (count) {
    memcpy(out + pushed, f->data + f->pos, count);
  }
  f->pos += count;
  return count + pushed;
}

static inline size_t gzfread(voidp buf, size_t size, size_t n, gzFile f) {
  if (!size || n > INT_MAX / size) {
    return 0;
  }
  int result = gzread(f, buf, size * n);
  return result > 0 ? (size_t)result / size : 0;
}

static inline int gzgetc(gzFile f) {
  Bytef c;
  return gzread(f, &c, 1) == 1 ? c : -1;
}

static inline int gzgetc_(gzFile f) {
  return gzgetc(f);
}

static inline int gzungetc(int c, gzFile f) {
  if (!f || f->writing || c < 0 || !__c_gz_load(f) || f->push_count >= 2 * f->buffer) {
    return -1;
  }
  if (!f->pushed) {
    f->pushed = malloc(2 * f->buffer);
    if (!f->pushed) {
      f->error = Z_MEM_ERROR;
      return -1;
    }
  }
  f->pushed[f->push_count++] = (Bytef)c;
  f->pending = 0;
  f->eof = 0;
  return c;
}

static inline char *gzgets(gzFile f, char *buf, int len) {
  if (!buf || len < 2) {
    return NULL;
  }
  int n = 0;
  while (n < len - 1) {
    int c = gzgetc(f);
    if (c < 0) {
      break;
    }
    buf[n++] = c;
    if (c == '\n') {
      break;
    }
  }
  if (!n) {
    return NULL;
  }
  buf[n] = 0;
  return buf;
}

static inline int gzrewind(gzFile f) {
  if (!f || f->writing || lseek(f->fd, f->start, SEEK_SET) < 0) {
    return -1;
  }
  free(f->data);
  f->data = NULL;
  f->allocated = f->size = f->pos = 0;
  free(f->pushed);
  f->pushed = NULL;
  f->push_count = f->pending = 0;
  f->started = 0;
  gzclearerr(f);
  return 0;
}

static inline z_off64_t gzseek64(gzFile f, z_off64_t offset, int origin) {
  if (!f || f->error || (origin != SEEK_SET && origin != SEEK_CUR)) {
    return -1;
  }
  if (origin == SEEK_CUR) {
    z_off64_t position = gztell64(f);
    if ((position > 0 && offset > INT64_MAX - position) ||
        (position < 0 && offset < INT64_MIN - position)) {
      return -1;
    }
    offset += position;
  }
  if (offset < 0) {
    return -1;
  }
  if (f->writing) {
    if ((size_t)offset < f->pos) {
      return -1;
    }
    f->pending = (size_t)offset - f->pos;
  } else {
    if ((size_t)offset < f->pos && gzrewind(f)) {
      return -1;
    }
    if (!__c_gz_load(f)) {
      return -1;
    }
    f->pos = (size_t)offset > f->size ? f->size : (size_t)offset;
    f->pending = (size_t)offset - f->pos;
    f->push_count = 0;
    f->eof = 0;
  }
  return offset;
}

static inline z_off_t gzseek(gzFile f, z_off_t n, int origin) {
  return gzseek64(f, n, origin);
}

static inline int __c_gz_emit(gzFile f, const Bytef *data, size_t n) {
  while (n) {
    ssize_t moved = write(f->fd, data, n);
    if (moved <= 0) {
      f->error = Z_ERRNO;
      return 0;
    }
    data += moved;
    n -= moved;
  }
  return 1;
}

static inline int __c_gz_append(gzFile f, const void *data, size_t n) {
  if (f->pending > INT_MAX - n || f->size > INT_MAX - n - f->pending) {
    return 0;
  }
  size_t add = f->pending + n;
  if (!__c_gz_reserve(f, f->size + add)) {
    return 0;
  }
  if (f->pending) {
    memset(f->data + f->size, 0, f->pending);
  }
  if (n) {
    memcpy(f->data + f->size + f->pending, data, n);
  }
  f->size += add;
  f->pos += add;
  f->pending = 0;
  f->started = 1;
  return 1;
}

/* Write byte-aligned non-final stored blocks for explicit flushes. A final
 * fixed block can follow them without another gzip header or dictionary. */
static inline int __c_gz_blocks(gzFile f, int finish) {
  size_t offset = 0;
  do {
    size_t n = f->size - offset;
    if (n > 65535) {
      n = 65535;
    }
    Bytef header[5] = {finish && offset + n == f->size, n, n >> 8, 255 - (n & 255),
                       255 - (n >> 8)};
    if (!__c_gz_emit(f, header, 5) || (n && !__c_gz_emit(f, f->data + offset, n))) {
      return 0;
    }
    offset += n;
  } while (offset < f->size);
  return 1;
}

static inline int gzflush(gzFile f, int flush) {
  if (!f || !f->writing || flush < 0 || flush > Z_FINISH) {
    return Z_STREAM_ERROR;
  }
  if (f->error) {
    return f->error;
  }
  if (f->pending && !__c_gz_append(f, NULL, 0)) {
    return Z_MEM_ERROR;
  }
  f->started = 1;
  if (f->direct) {
    if (!__c_gz_emit(f, f->data, f->size)) {
      return f->error;
    }
    f->size = 0;
    return Z_OK;
  }
  if (!f->member) {
    const Bytef head[10] = {31, 139, 8, 0, 0, 0, 0, 0, 0, 3};
    if (!__c_gz_emit(f, head, 10)) {
      return f->error;
    }
    f->member = 1;
    f->member_size = 0;
    f->crc = 0;
  }
  int finish = flush == Z_FINISH;
  if (finish && f->level) {
    size_t size = 0;
    Bytef *block = zc_compress(ZC_DEFLATE, f->data, f->size, f->level, &size);
    if (!block) {
      return f->error = Z_MEM_ERROR;
    }
    int written = __c_gz_emit(f, block, size);
    free(block);
    if (!written) {
      return f->error;
    }
  } else if (!__c_gz_blocks(f, finish)) {
    return f->error;
  }
  f->crc = ziran_zip_crc32(f->crc, f->data, f->size);
  f->member_size += f->size;
  f->size = 0;
  if (finish) {
    Bytef end[8];
    __c_zip_write32(end, f->crc);
    __c_zip_write32(end + 4, f->member_size);
    if (!__c_gz_emit(f, end, sizeof end)) {
      return f->error;
    }
    f->member = 0;
  } else if (flush != Z_NO_FLUSH && !__c_gz_blocks(f, 0)) {
    return f->error;
  }
  return Z_OK;
}

static inline int gzsetparams(gzFile f, int level, int strategy) {
  if (!f || !f->writing || level < -1 || level > 9 || strategy < 0 ||
      strategy > Z_FIXED) {
    return Z_STREAM_ERROR;
  }
  if (f->size && gzflush(f, Z_PARTIAL_FLUSH) != Z_OK) {
    return f->error;
  }
  f->level = level;
  f->strategy = strategy;
  return Z_OK;
}

static inline int gzwrite(gzFile f, voidpc src, unsigned n) {
  if (!f || !f->writing || f->error || !n || n > INT_MAX || !__c_gz_append(f, src, n)) {
    return 0;
  }
  if (f->size >= f->buffer && gzflush(f, Z_NO_FLUSH) != Z_OK) {
    return 0;
  }
  return n;
}

static inline size_t gzfwrite(voidpc data, size_t size, size_t count, gzFile f) {
  if (!size || count > INT_MAX / size) {
    return 0;
  }
  return gzwrite(f, data, size * count) / size;
}

static inline int gzputc(gzFile f, int c) {
  Bytef value = c;
  return gzwrite(f, &value, 1) == 1 ? value : -1;
}

static inline int gzputs(gzFile f, const char *s) {
  size_t n = strlen(s);
  return n <= INT_MAX && (size_t)gzwrite(f, s, n) == n ? (int)n : -1;
}

static inline int gzvprintf(gzFile f, const char *fmt, va_list ap) {
  if (!f || !f->writing) {
    return Z_STREAM_ERROR;
  }
  char *text = malloc(f->buffer);
  if (!text) {
    return f->error = Z_MEM_ERROR;
  }
  int n = vsnprintf(text, f->buffer, fmt, ap);
  int result = n > 0 && (size_t)n < f->buffer ? gzwrite(f, text, n) : 0;
  free(text);
  return result;
}

static inline int gzprintf(gzFile f, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int result = gzvprintf(f, fmt, ap);
  va_end(ap);
  return result;
}

static inline int gzclose(gzFile f) {
  if (!f) {
    return Z_STREAM_ERROR;
  }
  int result = f->writing ? gzflush(f, Z_FINISH)
                          : (f->error == Z_BUF_ERROR ? Z_BUF_ERROR : Z_OK);
  if (close(f->fd)) {
    result = Z_ERRNO;
  }
  free(f->data);
  free(f->pushed);
  free(f);
  return result;
}

static inline int gzclose_r(gzFile f) {
  return f && !f->writing ? gzclose(f) : Z_STREAM_ERROR;
}

static inline int gzclose_w(gzFile f) {
  return f && f->writing ? gzclose(f) : Z_STREAM_ERROR;
}
#endif
