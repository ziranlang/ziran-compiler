#ifndef ZIRAN_C_ZSTD_H
#define ZIRAN_C_ZSTD_H
#include "../../../../../modules/zip/zstd.c"
#define ZSTD_CONTENTSIZE_UNKNOWN ZS_UNKNOWN
#define ZSTD_CONTENTSIZE_ERROR (ZS_UNKNOWN - 1)
typedef ZsEncoder ZSTD_CCtx;
typedef ZsDecoder ZSTD_DCtx;
typedef ZsIn ZSTD_inBuffer;
typedef ZsOut ZSTD_outBuffer;

typedef enum {
  ZSTD_e_continue = 0,
  ZSTD_e_flush = 1,
  ZSTD_e_end = 2
} ZSTD_EndDirective;

typedef enum { ZSTD_c_compressionLevel = 100 } ZSTD_cParameter;

static inline unsigned ZSTD_isError(size_t n) {
  return n == ZS_ERROR;
}

static inline uint64_t ZSTD_getFrameContentSize(const void *p, size_t len) {
  return zs_size(p, len);
}

static inline ZSTD_CCtx *ZSTD_createCCtx(void) {
  return zs_encoder();
}

static inline size_t ZSTD_freeCCtx(ZSTD_CCtx *c) {
  free(c);
  return 0;
}

static inline size_t ZSTD_CCtx_setParameter(ZSTD_CCtx *c, ZSTD_cParameter key,
                                            int value) {
  if (!c || c->active || key != ZSTD_c_compressionLevel) {
    return ZS_ERROR;
  }
  c->level = value == 0 ? 3 : value < 0 ? 1 : value > 22 ? 22 : value;
  return 0;
}

static inline size_t ZSTD_CCtx_setPledgedSrcSize(ZSTD_CCtx *c, uint64_t n) {
  if (!c || c->active) {
    return ZS_ERROR;
  }
  c->pledge = n;
  return 0;
}

static inline size_t ZSTD_compressStream2(ZSTD_CCtx *c, ZSTD_outBuffer *out,
                                          ZSTD_inBuffer *in, ZSTD_EndDirective mode) {
  return zs_encode(c, out, in, mode);
}

static inline ZSTD_DCtx *ZSTD_createDCtx(void) {
  return calloc(1, sizeof(ZSTD_DCtx));
}

static inline size_t ZSTD_freeDCtx(ZSTD_DCtx *d) {
  if (d) {
    free(d->window);
  }
  free(d);
  return 0;
}

static inline size_t ZSTD_decompressStream(ZSTD_DCtx *d, ZSTD_outBuffer *out,
                                           ZSTD_inBuffer *in) {
  return zs_decode(d, out, in);
}
#endif
