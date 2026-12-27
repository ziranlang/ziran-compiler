#ifndef ZIRAN_C_INFLATE_BACK_H
#define ZIRAN_C_INFLATE_BACK_H

#define ZLIB_VERSION "1.3.0.1-motley"
#ifdef ZLIB_CONST
#define z_const const
#else
#define z_const
#endif

typedef void *voidpf;
typedef voidpf (*alloc_func)(voidpf, uInt, uInt);
typedef void (*free_func)(voidpf, voidpf);
typedef unsigned (*in_func)(void *, z_const unsigned char **);
typedef int (*out_func)(void *, unsigned char *, unsigned);

struct internal_state {
  Bytef *window;
  unsigned capacity;
};

typedef struct z_stream_s {
  z_const Bytef *next_in;
  uInt avail_in;
  uLong total_in;
  Bytef *next_out;
  uInt avail_out;
  uLong total_out;
  z_const char *msg;
  struct internal_state *state;
  alloc_func zalloc;
  free_func zfree;
  voidpf opaque;
  int data_type;
  uLong adler, reserved;
} z_stream;

typedef z_stream *z_streamp;

static voidpf __c_zalloc(voidpf opaque, uInt items, uInt size) {
  (void)opaque;
  return calloc(items, size);
}

static void __c_zfree(voidpf opaque, voidpf address) {
  (void)opaque;
  free(address);
}

static inline int inflateBackInit_(z_streamp s, int bits, unsigned char *window,
                                   const char *version, int size) {
  if (!version || *version != ZLIB_VERSION[0] || size != sizeof(z_stream)) {
    return Z_VERSION_ERROR;
  }
  if (!s || !window || bits < 8 || bits > 15) {
    return Z_STREAM_ERROR;
  }
  s->msg = NULL;
  if (!s->zalloc) {
    s->zalloc = __c_zalloc;
    s->opaque = NULL;
  }
  if (!s->zfree) {
    s->zfree = __c_zfree;
  }
  struct internal_state *state = s->zalloc(s->opaque, 1, sizeof(struct internal_state));
  if (!state) {
    return Z_MEM_ERROR;
  }
  state->capacity = 1u << bits;
  state->window = window;
  s->state = state;
  return Z_OK;
}

#define inflateBackInit(s, b, w)                                                       \
  inflateBackInit_((s), (b), (w), ZLIB_VERSION, sizeof(z_stream))

struct __c_zcallbacks {
  in_func read;
  out_func write;
  void *source, *sink;
};

static size_t __c_zread_piece(void *arg, const unsigned char **bytes) {
  struct __c_zcallbacks *io = arg;
  z_const Bytef *part = NULL;
  unsigned n = io->read(io->source, &part);
  *bytes = part;
  return n;
}

static int __c_zwrite_piece(void *arg, const unsigned char *bytes, size_t n) {
  struct __c_zcallbacks *io = arg;
  return !io->write(io->sink, (Bytef *)bytes, (unsigned)n);
}

static inline int inflateBack(z_streamp s, in_func in, void *source, out_func out,
                              void *sink) {
  if (!s || !s->state) {
    return Z_STREAM_ERROR;
  }
  s->msg = NULL;
  struct __c_zcallbacks io = {in, out, source, sink};
  const Bytef *bytes = s->next_in;
  size_t length = s->avail_in;
  const char *error;
  int result =
      ziran_zip_inflate_window(&bytes, &length, __c_zread_piece, &io, s->state->window,
                               s->state->capacity, __c_zwrite_piece, &io, &error);
  s->next_in = (Bytef *)bytes;
  s->avail_in = (uInt)length;
  s->msg = (char *)error;
  return result == 1 ? Z_STREAM_END : result == 0 ? Z_DATA_ERROR : Z_BUF_ERROR;
}

static inline int inflateBackEnd(z_streamp s) {
  if (!s || !s->state || !s->zfree) {
    return Z_STREAM_ERROR;
  }
  s->zfree(s->opaque, s->state);
  s->state = NULL;
  return Z_OK;
}
#endif
