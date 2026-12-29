/* WebP metadata editing. Files keep their frames, but the functions that add,
 * extract or time frames and WebPAnimEncoder are not declared. */
#ifndef WEBP_WEBP_MUX_H_
#define WEBP_WEBP_MUX_H_
#include "../../../../../../modules/raster/webp_mux.h"
#include "mux_types.h"

#define WEBP_MUX_ABI_VERSION 0x0109

typedef ZrwMux WebPMux;

typedef enum WebPMuxError {
  WEBP_MUX_OK = 1,
  WEBP_MUX_NOT_FOUND = 0,
  WEBP_MUX_INVALID_ARGUMENT = -1,
  WEBP_MUX_BAD_DATA = -2,
  WEBP_MUX_MEMORY_ERROR = -3,
  WEBP_MUX_NOT_ENOUGH_DATA = -4
} WebPMuxError;

typedef enum WebPChunkId {
  WEBP_CHUNK_VP8X,
  WEBP_CHUNK_ICCP,
  WEBP_CHUNK_ANIM,
  WEBP_CHUNK_ANMF,
  WEBP_CHUNK_DEPRECATED,
  WEBP_CHUNK_ALPHA,
  WEBP_CHUNK_IMAGE,
  WEBP_CHUNK_EXIF,
  WEBP_CHUNK_XMP,
  WEBP_CHUNK_UNKNOWN,
  WEBP_CHUNK_NIL
} WebPChunkId;

WEBP_EXTERN int WebPGetMuxVersion(void) {
  return 1 << 16 | 5 << 8;
}

WEBP_EXTERN WebPMux *WebPMuxNew(void) {
  return calloc(1, sizeof(WebPMux));
}

WEBP_EXTERN void WebPMuxDelete(WebPMux *mux) {
  if (mux) {
    zrw_close_mux(mux);
  }
}

WEBP_EXTERN WebPMux *WebPMuxCreate(const WebPData *bitstream, int copy_data) {
  return bitstream ? zrw_open_mux(*bitstream, copy_data) : 0;
}

WEBP_EXTERN WebPMuxError WebPMuxSetChunk(WebPMux *mux, const char fourcc[4],
                                         const WebPData *chunk_data, int copy_data) {
  if (!mux || !fourcc || !chunk_data) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_set_chunk(mux, zrw_u32((const uint8_t *)fourcc), *chunk_data,
                                     copy_data);
}

WEBP_EXTERN WebPMuxError WebPMuxGetChunk(const WebPMux *mux, const char fourcc[4],
                                         WebPData *chunk_data) {
  if (!mux || !fourcc || !chunk_data) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_get_chunk(mux, zrw_u32((const uint8_t *)fourcc), chunk_data);
}

WEBP_EXTERN WebPMuxError WebPMuxDeleteChunk(WebPMux *mux, const char fourcc[4]) {
  if (!mux || !fourcc) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_delete_chunk(mux, zrw_u32((const uint8_t *)fourcc));
}

WEBP_EXTERN WebPMuxError WebPMuxSetImage(WebPMux *mux, const WebPData *bitstream,
                                         int copy_data) {
  if (!mux || !bitstream) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_set_image(mux, *bitstream, copy_data);
}

WEBP_EXTERN WebPMuxError WebPMuxGetCanvasSize(const WebPMux *mux, int *width,
                                              int *height) {
  uint32_t flags;
  if (!mux || !width || !height) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_canvas(mux, width, height, &flags);
}

WEBP_EXTERN WebPMuxError WebPMuxGetFeatures(const WebPMux *mux, uint32_t *flags) {
  int width, height;
  if (!mux || !flags) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  return (WebPMuxError)zrw_canvas(mux, &width, &height, flags);
}

WEBP_EXTERN WebPMuxError WebPMuxNumChunks(const WebPMux *mux, WebPChunkId id,
                                          int *num_elements) {
  if (!mux || !num_elements) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  *num_elements = zrw_count_parts(
      mux,
      id == WEBP_CHUNK_DEPRECATED || id >= WEBP_CHUNK_NIL ? ZRW_ID_UNKNOWN : (int)id);
  return WEBP_MUX_OK;
}

WEBP_EXTERN WebPMuxError WebPMuxAssemble(WebPMux *mux, WebPData *assembled_data) {
  if (!assembled_data) {
    return WEBP_MUX_INVALID_ARGUMENT;
  }
  *assembled_data = (WebPData){0};
  return mux ? (WebPMuxError)zrw_assemble(mux, assembled_data)
             : WEBP_MUX_INVALID_ARGUMENT;
}
#endif
