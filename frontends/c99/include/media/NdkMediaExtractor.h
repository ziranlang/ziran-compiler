#ifndef ZIRAN_C99_MEDIA_NDK_MEDIA_EXTRACTOR_H
#define ZIRAN_C99_MEDIA_NDK_MEDIA_EXTRACTOR_H
#include <media/NdkMediaFormat.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>

typedef enum {
  AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC,
  AMEDIAEXTRACTOR_SEEK_NEXT_SYNC,
  AMEDIAEXTRACTOR_SEEK_CLOSEST_SYNC
} SeekMode;

enum {
  AMEDIAEXTRACTOR_SAMPLE_FLAG_SYNC = 1,
  AMEDIAEXTRACTOR_SAMPLE_FLAG_ENCRYPTED = 2
};

/* The fd and byte cursor belong to this extractor. Positioned reads leave
 * the caller's file offset alone, including when two extractors share a file. */
typedef struct AMediaExtractor {
  int fd, selected;
  off64_t start;
  uint32_t bytes, cursor, rate, channels, width;
} AMediaExtractor;

static inline AMediaExtractor *AMediaExtractor_new(void) {
  AMediaExtractor *e = calloc(1, sizeof *e);
  if (e) {
    e->fd = -1;
  }
  return e;
}

static inline media_status_t AMediaExtractor_delete(AMediaExtractor *e) {
  if (e && e->fd >= 0) {
    close(e->fd);
  }
  free(e);
  return AMEDIA_OK;
}

static inline uint32_t __c_wave_u16(const uint8_t *p) {
  return p[0] | ((uint32_t)p[1] << 8);
}

static inline uint32_t __c_wave_u32(const uint8_t *p) {
  return __c_wave_u16(p) | (__c_wave_u16(p + 2) << 16);
}

/* Bound every chunk by both the caller's file slice and the RIFF size.
 * Integer PCM has one interleaved track. Keep complete input frames only. */
static inline media_status_t AMediaExtractor_setDataSourceFd(AMediaExtractor *e, int fd,
                                                             off64_t offset,
                                                             off64_t length) {
  if (e->fd >= 0 || offset < 0 || length < 12 || offset > INT64_MAX - length) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  uint8_t h[16];
  if (pread64(fd, h, 12, offset) != 12 || memcmp(h, "RIFF", 4) ||
      memcmp(h + 8, "WAVE", 4)) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  off64_t end = (off64_t)__c_wave_u32(h + 4) + 8;
  if (end > length) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  uint32_t channels = 0, rate = 0, width = 0;
  off64_t pos = 12;
  while (end - pos >= 8) {
    if (pread64(fd, h, 8, offset + pos) != 8) {
      return AMEDIA_ERROR_IO;
    }
    uint32_t size = __c_wave_u32(h + 4);
    pos += 8;
    if (size > end - pos) {
      return AMEDIA_ERROR_UNKNOWN;
    }
    if (!memcmp(h, "fmt ", 4)) {
      if (size < 16 || pread64(fd, h, 16, offset + pos) != 16 || __c_wave_u16(h) != 1) {
        return AMEDIA_ERROR_UNKNOWN;
      }
      channels = __c_wave_u16(h + 2);
      rate = __c_wave_u32(h + 4);
      uint32_t bits = __c_wave_u16(h + 14);
      if (!channels || channels > 8 || !rate || rate > INT_MAX || !bits || bits > 32 ||
          bits % 8) {
        return AMEDIA_ERROR_UNKNOWN;
      }
      width = bits / 8;
      if (__c_wave_u16(h + 12) != channels * width) {
        return AMEDIA_ERROR_UNKNOWN;
      }
    } else if (!memcmp(h, "data", 4) && width) {
      int copy = dup(fd);
      if (copy < 0) {
        return AMEDIA_ERROR_IO;
      }
      e->fd = copy;
      e->start = offset + pos;
      e->bytes = size - size % (channels * width);
      e->channels = channels;
      e->width = width;
      e->rate = rate;
      return AMEDIA_OK;
    }
    pos += (off64_t)size + (size & 1);
  }
  return AMEDIA_ERROR_UNKNOWN;
}

static inline size_t AMediaExtractor_getTrackCount(AMediaExtractor *e) {
  return e->fd >= 0;
}

static inline AMediaFormat *AMediaExtractor_getFileFormat(AMediaExtractor *e) {
  if (e->fd < 0) {
    return NULL;
  }
  AMediaFormat *f = AMediaFormat_new();
  if (f) {
    AMediaFormat_setString(f, "mime", "audio/x-wav");
  }
  return f;
}

static inline int64_t __c_wave_time(AMediaExtractor *e, uint32_t offset) {
  return (int64_t)(offset / (e->channels * e->width)) * 1000000 / e->rate;
}

static inline AMediaFormat *AMediaExtractor_getTrackFormat(AMediaExtractor *e,
                                                           size_t index) {
  if (e->fd < 0 || index) {
    return NULL;
  }
  AMediaFormat *f = AMediaFormat_new();
  if (f) {
    AMediaFormat_setString(f, "mime", "audio/raw");
    AMediaFormat_setInt32(f, "sample-rate", e->rate);
    AMediaFormat_setInt32(f, "channel-count", e->channels);
    AMediaFormat_setInt64(f, "durationUs", __c_wave_time(e, e->bytes));
    AMediaFormat_setInt32(f, "pcm-encoding", 2);
  }
  return f;
}

static inline media_status_t AMediaExtractor_selectTrack(AMediaExtractor *e,
                                                         size_t index) {
  if (e->fd < 0 || index) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  if (!e->selected) {
    e->cursor = 0;
  }
  e->selected = 1;
  return AMEDIA_OK;
}

static inline media_status_t AMediaExtractor_unselectTrack(AMediaExtractor *e,
                                                           size_t index) {
  if (e->fd < 0 || index) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  e->selected = 0;
  return AMEDIA_OK;
}

/* Android 9's WAV source limits both input and converted packets to 32 KiB. */
static inline uint32_t __c_wave_packet(AMediaExtractor *e) {
  if (!e->selected || e->cursor >= e->bytes) {
    return 0;
  }
  uint32_t capacity = e->width == 1 ? 16384 : 32768;
  capacity -= capacity % (e->channels * e->width);
  uint32_t left = e->bytes - e->cursor;
  return left < capacity ? left : capacity;
}

static inline ssize_t AMediaExtractor_getSampleSize(AMediaExtractor *e) {
  uint32_t n = __c_wave_packet(e);
  return n ? (ssize_t)(2 * (n / e->width)) : -1;
}

static inline ssize_t AMediaExtractor_readSampleData(AMediaExtractor *e, uint8_t *out,
                                                     size_t capacity) {
  ssize_t size = AMediaExtractor_getSampleSize(e);
  if (size < 0 || (size_t)size > capacity) {
    return -1;
  }
  uint32_t n = __c_wave_packet(e);
  if (e->width == 2) {
    return pread64(e->fd, out, n, e->start + e->cursor) == n ? size : -1;
  }
  /* Return little-endian signed 16-bit samples, independent of host alignment. */
  uint8_t *raw = malloc(n);
  if (!raw) {
    return -1;
  }
  if (pread64(e->fd, raw, n, e->start + e->cursor) != n) {
    free(raw);
    return -1;
  }
  for (uint32_t i = 0, j = 0; i < n; i += e->width, j += 2) {
    if (e->width == 1) {
      out[j] = 0;
      out[j + 1] = raw[i] ^ 128;
    } else {
      out[j] = raw[i + e->width - 2];
      out[j + 1] = raw[i + e->width - 1];
    }
  }
  free(raw);
  return size;
}

static inline int AMediaExtractor_getSampleTrackIndex(AMediaExtractor *e) {
  return __c_wave_packet(e) ? 0 : -1;
}

static inline uint32_t AMediaExtractor_getSampleFlags(AMediaExtractor *e) {
  return __c_wave_packet(e) ? AMEDIAEXTRACTOR_SAMPLE_FLAG_SYNC : UINT32_MAX;
}

static inline int64_t AMediaExtractor_getSampleTime(AMediaExtractor *e) {
  return __c_wave_packet(e) ? __c_wave_time(e, e->cursor) : -1;
}

static inline bool AMediaExtractor_advance(AMediaExtractor *e) {
  uint32_t n = __c_wave_packet(e);
  e->cursor += n;
  return n != 0;
}

static inline media_status_t AMediaExtractor_seekTo(AMediaExtractor *e, int64_t time_us,
                                                    SeekMode mode) {
  /* Every PCM frame is a sync point. Check the bound before multiplying. */
  (void)mode;
  if (!e->selected || time_us < 0) {
    return AMEDIA_ERROR_END_OF_STREAM;
  }
  if (time_us > __c_wave_time(e, e->bytes)) {
    e->cursor = e->bytes;
  } else {
    uint64_t frame = (uint64_t)time_us * e->rate / 1000000;
    e->cursor = (uint32_t)(frame * e->width * e->channels);
  }
  return __c_wave_packet(e) ? AMEDIA_OK : AMEDIA_ERROR_END_OF_STREAM;
}
#endif
