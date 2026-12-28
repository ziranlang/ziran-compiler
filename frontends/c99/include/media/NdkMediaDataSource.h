#ifndef ZIRAN_C99_MEDIA_NDK_MEDIA_DATA_SOURCE_H
#define ZIRAN_C99_MEDIA_NDK_MEDIA_DATA_SOURCE_H
#include <media/NdkMediaError.h>
#include <__file_types.h>
#include <__ssize.h>
#include <stdlib.h>

typedef ssize_t (*AMediaDataSourceReadAt)(void *, off64_t, void *, size_t);
typedef ssize_t (*AMediaDataSourceGetSize)(void *);
typedef void (*AMediaDataSourceClose)(void *);

typedef struct AMediaDataSource {
  void *userdata;
  AMediaDataSourceReadAt read_at;
  AMediaDataSourceGetSize get_size;
  AMediaDataSourceClose close;
} AMediaDataSource;

static inline AMediaDataSource *AMediaDataSource_new(void) {
  return calloc(1, sizeof(AMediaDataSource));
}

/* This handle holds callback settings. Each extractor that accepted them
 * closes its own stream, independently of the handle's lifetime. */
static inline void AMediaDataSource_delete(AMediaDataSource *s) {
  free(s);
}

static inline void AMediaDataSource_setUserdata(AMediaDataSource *s, void *data) {
  s->userdata = data;
}

static inline void AMediaDataSource_setReadAt(AMediaDataSource *s,
                                              AMediaDataSourceReadAt read_at) {
  s->read_at = read_at;
}

static inline void AMediaDataSource_setGetSize(AMediaDataSource *s,
                                               AMediaDataSourceGetSize get_size) {
  s->get_size = get_size;
}

static inline void AMediaDataSource_setClose(AMediaDataSource *s,
                                             AMediaDataSourceClose close) {
  s->close = close;
}
#endif
