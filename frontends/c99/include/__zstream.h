#ifndef ZIRAN_C_ZSTREAM_H
#define ZIRAN_C_ZSTREAM_H
#define ZLIB_VERNUM 0x1301
#define ZLIB_VER_MAJOR 1
#define ZLIB_VER_MINOR 3
#define ZLIB_VER_REVISION 0
#define ZLIB_VER_SUBREVISION 1
#define MAX_WBITS 15
#define MAX_MEM_LEVEL 9
#define Z_DEFLATED 8
#define Z_BINARY 0
#define Z_TEXT 1
#define Z_ASCII Z_TEXT
#define Z_UNKNOWN 2
#define Z_TREES 6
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
  void *encoder;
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

typedef struct gz_header_s {
  int text;
  uLong time;
  int xflags, os;
  Bytef *extra;
  uInt extra_len, extra_max;
  Bytef *name;
  uInt name_max;
  Bytef *comment;
  uInt comm_max;
  int hcrc, done;
} gz_header;

typedef gz_header *gz_headerp;

static inline const char *zlibVersion(void) {
  return ZLIB_VERSION;
}

static inline unsigned __c_zsize(size_t n) {
  return n == 2 ? 0 : n == 4 ? 1 : n == 8 ? 2 : 3;
}

static inline uLong zlibCompileFlags(void) {
  return __c_zsize(sizeof(uInt)) | (__c_zsize(sizeof(uLong)) << 2) |
         (__c_zsize(sizeof(voidpf)) << 4) | (__c_zsize(sizeof(z_off_t)) << 6);
}
#endif
