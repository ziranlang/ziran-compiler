/* The libwebp API over the raster module's WebP codec. */
#ifndef WEBP_WEBP_TYPES_H_
#define WEBP_WEBP_TYPES_H_
#include <inttypes.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define WEBP_INLINE inline
#define WEBP_NODISCARD
#define WEBP_EXTERN static inline
#define WEBP_ABI_IS_INCOMPATIBLE(a, b) (((a) >> 8) != ((b) >> 8))

WEBP_EXTERN void *WebPMalloc(size_t size) {
  return malloc(size);
}

WEBP_EXTERN void WebPFree(void *ptr) {
  free(ptr);
}
#endif
