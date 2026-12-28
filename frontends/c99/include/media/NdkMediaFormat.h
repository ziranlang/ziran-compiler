#ifndef ZIRAN_C99_MEDIA_NDK_MEDIA_FORMAT_H
#define ZIRAN_C99_MEDIA_NDK_MEDIA_FORMAT_H
#include <media/NdkMediaError.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* These keys are addressable pointer objects in libmediandk. */
const char *AMEDIAFORMAT_KEY_AAC_DRC_ATTENUATION_FACTOR = "aac-drc-cut-level";
const char *AMEDIAFORMAT_KEY_AAC_DRC_BOOST_FACTOR = "aac-drc-boost-level";
const char *AMEDIAFORMAT_KEY_AAC_DRC_HEAVY_COMPRESSION = "aac-drc-heavy-compression";
const char *AMEDIAFORMAT_KEY_AAC_DRC_TARGET_REFERENCE_LEVEL = "aac-target-ref-level";
const char *AMEDIAFORMAT_KEY_AAC_ENCODED_TARGET_LEVEL = "aac-encoded-target-level";
const char *AMEDIAFORMAT_KEY_AAC_MAX_OUTPUT_CHANNEL_COUNT =
    "aac-max-output-channel_count";
const char *AMEDIAFORMAT_KEY_AAC_PROFILE = "aac-profile";
const char *AMEDIAFORMAT_KEY_AAC_SBR_MODE = "aac-sbr-mode";
const char *AMEDIAFORMAT_KEY_AUDIO_SESSION_ID = "audio-session-id";
const char *AMEDIAFORMAT_KEY_BITRATE_MODE = "bitrate-mode";
const char *AMEDIAFORMAT_KEY_BIT_RATE = "bitrate";
const char *AMEDIAFORMAT_KEY_CAPTURE_RATE = "capture-rate";
const char *AMEDIAFORMAT_KEY_CHANNEL_COUNT = "channel-count";
const char *AMEDIAFORMAT_KEY_CHANNEL_MASK = "channel-mask";
const char *AMEDIAFORMAT_KEY_COLOR_FORMAT = "color-format";
const char *AMEDIAFORMAT_KEY_COLOR_RANGE = "color-range";
const char *AMEDIAFORMAT_KEY_COLOR_STANDARD = "color-standard";
const char *AMEDIAFORMAT_KEY_COLOR_TRANSFER = "color-transfer";
const char *AMEDIAFORMAT_KEY_COMPLEXITY = "complexity";
const char *AMEDIAFORMAT_KEY_CSD = "csd";
const char *AMEDIAFORMAT_KEY_CSD_0 = "csd-0";
const char *AMEDIAFORMAT_KEY_CSD_1 = "csd-1";
const char *AMEDIAFORMAT_KEY_CSD_2 = "csd-2";
const char *AMEDIAFORMAT_KEY_DISPLAY_CROP = "crop";
const char *AMEDIAFORMAT_KEY_DISPLAY_HEIGHT = "display-height";
const char *AMEDIAFORMAT_KEY_DISPLAY_WIDTH = "display-width";
const char *AMEDIAFORMAT_KEY_DURATION = "durationUs";
const char *AMEDIAFORMAT_KEY_FLAC_COMPRESSION_LEVEL = "flac-compression-level";
const char *AMEDIAFORMAT_KEY_FRAME_RATE = "frame-rate";
const char *AMEDIAFORMAT_KEY_GRID_COLUMNS = "grid-cols";
const char *AMEDIAFORMAT_KEY_GRID_ROWS = "grid-rows";
const char *AMEDIAFORMAT_KEY_HDR_STATIC_INFO = "hdr-static-info";
const char *AMEDIAFORMAT_KEY_HEIGHT = "height";
const char *AMEDIAFORMAT_KEY_INTRA_REFRESH_PERIOD = "intra-refresh-period";
const char *AMEDIAFORMAT_KEY_IS_ADTS = "is-adts";
const char *AMEDIAFORMAT_KEY_IS_AUTOSELECT = "is-autoselect";
const char *AMEDIAFORMAT_KEY_IS_DEFAULT = "is-default";
const char *AMEDIAFORMAT_KEY_IS_FORCED_SUBTITLE = "is-forced-subtitle";
const char *AMEDIAFORMAT_KEY_I_FRAME_INTERVAL = "i-frame-interval";
const char *AMEDIAFORMAT_KEY_LANGUAGE = "language";
const char *AMEDIAFORMAT_KEY_LATENCY = "latency";
const char *AMEDIAFORMAT_KEY_LEVEL = "level";
const char *AMEDIAFORMAT_KEY_MAX_HEIGHT = "max-height";
const char *AMEDIAFORMAT_KEY_MAX_INPUT_SIZE = "max-input-size";
const char *AMEDIAFORMAT_KEY_MAX_WIDTH = "max-width";
const char *AMEDIAFORMAT_KEY_MIME = "mime";
const char *AMEDIAFORMAT_KEY_MPEG_USER_DATA = "mpeg-user-data";
const char *AMEDIAFORMAT_KEY_OPERATING_RATE = "operating-rate";
const char *AMEDIAFORMAT_KEY_PCM_ENCODING = "pcm-encoding";
const char *AMEDIAFORMAT_KEY_PRIORITY = "priority";
const char *AMEDIAFORMAT_KEY_PROFILE = "profile";
const char *AMEDIAFORMAT_KEY_PUSH_BLANK_BUFFERS_ON_STOP =
    "push-blank-buffers-on-shutdown";
const char *AMEDIAFORMAT_KEY_REPEAT_PREVIOUS_FRAME_AFTER =
    "repeat-previous-frame-after";
const char *AMEDIAFORMAT_KEY_ROTATION = "rotation-degrees";
const char *AMEDIAFORMAT_KEY_SAMPLE_RATE = "sample-rate";
const char *AMEDIAFORMAT_KEY_SEI = "sei";
const char *AMEDIAFORMAT_KEY_SLICE_HEIGHT = "slice-height";
const char *AMEDIAFORMAT_KEY_STRIDE = "stride";
const char *AMEDIAFORMAT_KEY_TEMPORAL_LAYERING = "ts-schema";
const char *AMEDIAFORMAT_KEY_TEMPORAL_LAYER_ID = "temporal-layer-id";
const char *AMEDIAFORMAT_KEY_TILE_HEIGHT = "tile-height";
const char *AMEDIAFORMAT_KEY_TILE_WIDTH = "tile-width";
const char *AMEDIAFORMAT_KEY_TIME_US = "timeUs";
const char *AMEDIAFORMAT_KEY_TRACK_ID = "track-id";
const char *AMEDIAFORMAT_KEY_TRACK_INDEX = "track-index";
const char *AMEDIAFORMAT_KEY_WIDTH = "width";

enum {
  __C_MEDIA_I32,
  __C_MEDIA_I64,
  __C_MEDIA_FLOAT,
  __C_MEDIA_DOUBLE,
  __C_MEDIA_SIZE,
  __C_MEDIA_RECT,
  __C_MEDIA_STRING,
  __C_MEDIA_BUFFER
};

typedef struct __c_media_entry {
  struct __c_media_entry *next;
  char *name;
  int type;
  int32_t i32, left, top, right, bottom;
  int64_t i64;
  float single;
  double real;
  size_t size;
  void *data;
  char *snapshot;
} __c_media_entry;

typedef struct AMediaFormat {
  __c_media_entry *first;
  char *description;
} AMediaFormat;

static inline AMediaFormat *AMediaFormat_new(void) {
  return (AMediaFormat *)calloc(1, sizeof(AMediaFormat));
}

static inline media_status_t AMediaFormat_delete(AMediaFormat *format) {
  if (format) {
    __c_media_entry *entry = format->first;
    while (entry) {
      __c_media_entry *next = entry->next;
      free(entry->name);
      free(entry->snapshot);
      free(entry->data);
      free(entry);
      entry = next;
    }
    free(format->description);
    free(format);
  }
  return AMEDIA_OK;
}

static inline void *__c_media_copy(const void *data, size_t size) {
  void *copy = malloc(size ? size : 1);
  if (copy && size) {
    memcpy(copy, data, size);
  }
  return copy;
}

/* Replacements retain the position of a key in the description. A previous
 * getString result has its own lifetime, independent of the stored value. */
static inline __c_media_entry *__c_media_put(AMediaFormat *format, const char *name,
                                             int type) {
  __c_media_entry **slot = &format->first;
  while (*slot && strcmp((*slot)->name, name)) {
    slot = &(*slot)->next;
  }
  __c_media_entry *entry = *slot;
  if (!entry) {
    entry = (__c_media_entry *)calloc(1, sizeof(__c_media_entry));
    if (!entry) {
      return NULL;
    }
    entry->name = (char *)__c_media_copy(name, strlen(name) + 1);
    if (!entry->name) {
      free(entry);
      return NULL;
    }
    *slot = entry;
  }
  free(entry->data);
  entry->data = NULL;
  entry->type = type;
  return entry;
}

static inline __c_media_entry *__c_media_get(AMediaFormat *format, const char *name,
                                             int type) {
  for (__c_media_entry *e = format->first; e; e = e->next) {
    if (!strcmp(e->name, name)) {
      return e->type == type ? e : NULL;
    }
  }
  return NULL;
}

#define __C_MEDIA_SCALAR(Name, T, field, tag)                                          \
  static inline void AMediaFormat_set##Name(AMediaFormat *f, const char *key,          \
                                            T value) {                                 \
    __c_media_entry *e = __c_media_put(f, key, tag);                                   \
    if (e) {                                                                           \
      e->field = value;                                                                \
    }                                                                                  \
  }                                                                                    \
  static inline bool AMediaFormat_get##Name(AMediaFormat *f, const char *key,          \
                                            T *out) {                                  \
    __c_media_entry *e = __c_media_get(f, key, tag);                                   \
    if (!e) {                                                                          \
      return false;                                                                    \
    }                                                                                  \
    *out = e->field;                                                                   \
    return true;                                                                       \
  }

// clang-format off
__C_MEDIA_SCALAR(Int32, int32_t, i32, __C_MEDIA_I32)
__C_MEDIA_SCALAR(Int64, int64_t, i64, __C_MEDIA_I64)
__C_MEDIA_SCALAR(Float, float, single, __C_MEDIA_FLOAT)
__C_MEDIA_SCALAR(Double, double, real, __C_MEDIA_DOUBLE)
__C_MEDIA_SCALAR(Size, size_t, size, __C_MEDIA_SIZE)
// clang-format on
#undef __C_MEDIA_SCALAR

static inline void AMediaFormat_setRect(AMediaFormat *f, const char *key, int32_t left,
                                        int32_t top, int32_t right, int32_t bottom) {
  __c_media_entry *e = __c_media_put(f, key, __C_MEDIA_RECT);
  if (e) {
    e->left = left;
    e->top = top;
    e->right = right;
    e->bottom = bottom;
  }
}

static inline bool AMediaFormat_getRect(AMediaFormat *f, const char *key, int32_t *left,
                                        int32_t *top, int32_t *right, int32_t *bottom) {
  __c_media_entry *e = __c_media_get(f, key, __C_MEDIA_RECT);
  if (!e) {
    return false;
  }
  *left = e->left;
  *top = e->top;
  *right = e->right;
  *bottom = e->bottom;
  return true;
}

static inline void __c_media_set_data(AMediaFormat *f, const char *key, int type,
                                      const void *data, size_t size) {
  /* The source may be a slice of the buffer being replaced. */
  void *copy = __c_media_copy(data, size);
  if (!copy) {
    return;
  }
  __c_media_entry *e = __c_media_put(f, key, type);
  if (!e) {
    free(copy);
    return;
  }
  e->data = copy;
  e->size = size;
}

static inline void AMediaFormat_setBuffer(AMediaFormat *f, const char *key,
                                          const void *data, size_t size) {
  __c_media_set_data(f, key, __C_MEDIA_BUFFER, data, size);
}

static inline bool AMediaFormat_getBuffer(AMediaFormat *f, const char *key, void **data,
                                          size_t *size) {
  __c_media_entry *e = __c_media_get(f, key, __C_MEDIA_BUFFER);
  if (!e) {
    return false;
  }
  *data = e->data;
  *size = e->size;
  return true;
}

static inline void AMediaFormat_setString(AMediaFormat *f, const char *key,
                                          const char *value) {
  __c_media_set_data(f, key, __C_MEDIA_STRING, value, strlen(value) + 1);
}

static inline bool AMediaFormat_getString(AMediaFormat *f, const char *key,
                                          const char **out) {
  __c_media_entry *e = __c_media_get(f, key, __C_MEDIA_STRING);
  if (!e) {
    return false;
  }
  char *snapshot = (char *)__c_media_copy(e->data, e->size);
  if (!snapshot) {
    return false;
  }
  free(e->snapshot);
  e->snapshot = snapshot;
  *out = snapshot;
  return true;
}

static inline int __c_media_render(char *dst, size_t size, __c_media_entry *e) {
  const char *end = e->next ? ", " : "";
  switch (e->type) {
  case __C_MEDIA_I32:
    return snprintf(dst, size, "%s: int32(%d)%s", e->name, e->i32, end);
  case __C_MEDIA_I64:
    return snprintf(dst, size, "%s: int64(%lld)%s", e->name, (long long)e->i64, end);
  case __C_MEDIA_FLOAT:
    return snprintf(dst, size, "%s: float(%f)%s", e->name, (double)e->single, end);
  case __C_MEDIA_DOUBLE:
    return snprintf(dst, size, "%s: double(%f)%s", e->name, e->real, end);
  case __C_MEDIA_SIZE:
    return snprintf(dst, size, "%s: size_t(%zu)%s", e->name, e->size, end);
  case __C_MEDIA_RECT:
    return snprintf(dst, size, "%s: Rect(%d, %d, %d, %d)%s", e->name, e->left, e->top,
                    e->right, e->bottom, end);
  case __C_MEDIA_STRING:
    return snprintf(dst, size, "%s: string(%s)%s", e->name, (const char *)e->data, end);
  case __C_MEDIA_BUFFER:
    return snprintf(dst, size, "%s: data%s", e->name, end);
  }
  return -1;
}

static inline const char *AMediaFormat_toString(AMediaFormat *f) {
  /* API 28 emits only a closing brace, even for an empty format. */
  size_t size = 2;
  for (__c_media_entry *e = f->first; e; e = e->next) {
    int n = __c_media_render(NULL, 0, e);
    if (n < 0 || (size_t)n > (size_t)-1 - size) {
      return NULL;
    }
    size += n;
  }
  char *text = (char *)malloc(size);
  if (!text) {
    return NULL;
  }
  size_t used = 0;
  for (__c_media_entry *e = f->first; e; e = e->next) {
    int n = __c_media_render(text + used, size - used, e);
    if (n < 0 || (size_t)n > size - used - 2) {
      free(text);
      return NULL;
    }
    used += n;
  }
  text[used] = '}';
  text[used + 1] = 0;
  free(f->description);
  f->description = text;
  return text;
}
#endif
