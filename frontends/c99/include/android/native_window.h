#ifndef ZIRAN_C99_ANDROID_NATIVE_WINDOW_H
#define ZIRAN_C99_ANDROID_NATIVE_WINDOW_H
#include <android/rect.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

enum ANativeWindow_LegacyFormat {
  WINDOW_FORMAT_RGBA_8888 = 1,
  WINDOW_FORMAT_RGBX_8888 = 2,
  WINDOW_FORMAT_RGB_565 = 4
};

typedef struct ANativeWindow_Buffer {
  int32_t width, height, stride, format;
  void *bits;
  uint32_t reserved[6];
} ANativeWindow_Buffer;

/* The producer end of an image queue held in the image. There is no display
 * surface, so the queue that creates the window supplies its operations. */
typedef struct ANativeWindow {
  int32_t width, height, format;
  void *queue;
  int (*lock)(void *queue, ANativeWindow_Buffer *out);
  int (*post)(void *queue);
} ANativeWindow;

static inline int32_t ANativeWindow_getWidth(ANativeWindow *w) {
  return w ? w->width : -EINVAL;
}

static inline int32_t ANativeWindow_getHeight(ANativeWindow *w) {
  return w ? w->height : -EINVAL;
}

static inline int32_t ANativeWindow_getFormat(ANativeWindow *w) {
  return w ? w->format : -EINVAL;
}

/* A locked buffer is always redrawn in full, so the dirty bounds widen to it. */
static inline int32_t ANativeWindow_lock(ANativeWindow *w, ANativeWindow_Buffer *out,
                                         ARect *dirty) {
  if (!w || !out) {
    return -EINVAL;
  }
  int status = w->lock(w->queue, out);
  if (!status && dirty) {
    dirty->left = 0;
    dirty->top = 0;
    dirty->right = out->width;
    dirty->bottom = out->height;
  }
  return status;
}

static inline int32_t ANativeWindow_unlockAndPost(ANativeWindow *w) {
  return w ? w->post(w->queue) : -EINVAL;
}
#endif
