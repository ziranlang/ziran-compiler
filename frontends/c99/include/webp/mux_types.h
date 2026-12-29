/* The types that <webp/demux.h> and <webp/mux.h> share. */
#ifndef WEBP_WEBP_MUX_TYPES_H_
#define WEBP_WEBP_MUX_TYPES_H_
#include "../../../../../../modules/raster/webp_core.h"
#include "types.h"

typedef ZrwData WebPData;

typedef enum WebPFeatureFlags {
  ANIMATION_FLAG = 0x02,
  XMP_FLAG = 0x04,
  EXIF_FLAG = 0x08,
  ALPHA_FLAG = 0x10,
  ICCP_FLAG = 0x20,
  ALL_VALID_FLAGS = 0x3e
} WebPFeatureFlags;

typedef enum WebPMuxAnimDispose {
  WEBP_MUX_DISPOSE_NONE,
  WEBP_MUX_DISPOSE_BACKGROUND
} WebPMuxAnimDispose;

typedef enum WebPMuxAnimBlend { WEBP_MUX_BLEND, WEBP_MUX_NO_BLEND } WebPMuxAnimBlend;

WEBP_EXTERN void WebPDataInit(WebPData *data) {
  if (data) {
    *data = (WebPData){0};
  }
}

/* Only for data that WebPDataCopy or WebPMuxAssemble allocated. */
WEBP_EXTERN void WebPDataClear(WebPData *data) {
  if (data) {
    free((void *)data->bytes);
    *data = (WebPData){0};
  }
}

WEBP_EXTERN int WebPDataCopy(const WebPData *src, WebPData *dst) {
  if (!src || !dst) {
    return 0;
  }
  *dst = (WebPData){0};
  if (src->bytes && src->size) {
    uint8_t *bytes = malloc(src->size);
    if (!bytes) {
      return 0;
    }
    memcpy(bytes, src->bytes, src->size);
    *dst = (WebPData){bytes, src->size};
  }
  return 1;
}
#endif
