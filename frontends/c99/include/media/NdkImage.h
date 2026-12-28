#ifndef ZIRAN_C99_MEDIA_NDK_IMAGE_H
#define ZIRAN_C99_MEDIA_NDK_IMAGE_H
#include <android/hardware_buffer.h>
#include <media/NdkMediaError.h>

enum AIMAGE_FORMATS { AIMAGE_FORMAT_RGBA_8888 = 1 };

typedef struct AImageCropRect {
  int32_t left, top, right, bottom;
} AImageCropRect;

/* One acquired frame. The owning queue clears buffer when it closes, which
 * leaves the image deletable but invalid for every other call. */
typedef struct AImage {
  AHardwareBuffer *buffer;
  uint8_t *data;
  int32_t width, height, format;
  int64_t timestamp;
  struct AImage **owner;
  int *slot;
} AImage;

static inline media_status_t __aimage_check(const AImage *image, const void *out) {
  if (!image || !out) {
    return AMEDIA_ERROR_INVALID_PARAMETER;
  }
  return image->buffer ? AMEDIA_OK : AMEDIA_ERROR_INVALID_OBJECT;
}

static inline media_status_t __aimage_plane(const AImage *image, int plane,
                                            const void *out) {
  media_status_t status = __aimage_check(image, out);
  return status == AMEDIA_OK && plane ? AMEDIA_ERROR_INVALID_PARAMETER : status;
}

#define __AIMAGE_GET(name, type, value)                                                \
  static inline media_status_t name(const AImage *image, type *out) {                  \
    media_status_t status = __aimage_check(image, out);                                \
    if (status == AMEDIA_OK) {                                                         \
      *out = value;                                                                    \
    }                                                                                  \
    return status;                                                                     \
  }
__AIMAGE_GET(AImage_getWidth, int32_t, image->width)
__AIMAGE_GET(AImage_getHeight, int32_t, image->height)
__AIMAGE_GET(AImage_getFormat, int32_t, image->format)
__AIMAGE_GET(AImage_getTimestamp, int64_t, image->timestamp)
__AIMAGE_GET(AImage_getNumberOfPlanes, int32_t, 1)
#undef __AIMAGE_GET

static inline media_status_t AImage_getCropRect(const AImage *image,
                                                AImageCropRect *out) {
  media_status_t status = __aimage_check(image, out);
  if (status == AMEDIA_OK) {
    out->left = 0;
    out->top = 0;
    out->right = image->width;
    out->bottom = image->height;
  }
  return status;
}

static inline media_status_t AImage_getPlanePixelStride(const AImage *image, int plane,
                                                        int32_t *out) {
  media_status_t status = __aimage_plane(image, plane, out);
  if (status == AMEDIA_OK) {
    *out = 4;
  }
  return status;
}

static inline int32_t __aimage_row_bytes(const AImage *image) {
  AHardwareBuffer_Desc d;
  AHardwareBuffer_describe(image->buffer, &d);
  return (int32_t)d.stride * 4;
}

static inline media_status_t AImage_getPlaneRowStride(const AImage *image, int plane,
                                                      int32_t *out) {
  media_status_t status = __aimage_plane(image, plane, out);
  if (status == AMEDIA_OK) {
    *out = __aimage_row_bytes(image);
  }
  return status;
}

static inline media_status_t AImage_getPlaneData(const AImage *image, int plane,
                                                 uint8_t **data, int *length) {
  media_status_t status = __aimage_plane(image, plane, data);
  if (status == AMEDIA_OK && !length) {
    status = AMEDIA_ERROR_INVALID_PARAMETER;
  }
  if (status == AMEDIA_OK) {
    *data = image->data;
    *length = (image->height - 1) * __aimage_row_bytes(image) + image->width * 4;
  }
  return status;
}

/* The buffer stays owned by the image. */
static inline media_status_t AImage_getHardwareBuffer(const AImage *image,
                                                      AHardwareBuffer **out) {
  media_status_t status = __aimage_check(image, out);
  if (status == AMEDIA_OK) {
    *out = image->buffer;
  }
  return status;
}

static inline void AImage_delete(AImage *image) {
  if (!image) {
    return;
  }
  if (image->buffer) {
    AHardwareBuffer_unlock(image->buffer, NULL);
    *image->slot = 0;
    *image->owner = NULL;
  }
  free(image);
}
#endif
