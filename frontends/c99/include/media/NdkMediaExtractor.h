#ifndef ZIRAN_C99_MEDIA_NDK_MEDIA_EXTRACTOR_H
#define ZIRAN_C99_MEDIA_NDK_MEDIA_EXTRACTOR_H
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaDataSource.h>
#include <media/__g711.h>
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

/* Own either a duplicated fd or a snapshot of the callback settings.
 * Each extractor has its own cursor and retained input packet. */
typedef struct AMediaExtractor {
  AMediaDataSource source;
  uint8_t *packet;
  uint8_t cache[2048];
  off64_t cache_start;
  size_t cached;
  uint32_t packet_size;
  int fd, selected;
  off64_t start;
  uint32_t bytes, cursor, rate, channels, width, encoding;
} AMediaExtractor;

static inline AMediaExtractor *AMediaExtractor_new(void) {
  AMediaExtractor *e = calloc(1, sizeof *e);
  if (e) {
    e->fd = -1;
  }
  return e;
}

static inline media_status_t AMediaExtractor_delete(AMediaExtractor *e) {
  if (e) {
    if (e->fd >= 0) {
      close(e->fd);
    }
    if (e->source.close) {
      e->source.close(e->source.userdata);
    }
    free(e->packet);
    free(e);
  }
  return AMEDIA_OK;
}

static inline uint32_t __c_wave_u16(const uint8_t *p) {
  return p[0] | ((uint32_t)p[1] << 8);
}

static inline uint32_t __c_wave_u32(const uint8_t *p) {
  return __c_wave_u16(p) | (__c_wave_u16(p + 2) << 16);
}

/* The API 28 callback bridge fills a request across short reads. A plain
 * negative callback result is an error even after a partial transfer. Only
 * Stagefright's own ERROR_END_OF_STREAM preserves those bytes. */
static inline ssize_t __c_wave_fill(AMediaExtractor *e, uint8_t *dst, size_t size,
                                    off64_t pos) {
  size_t done = 0;
  while (done < size) {
    ssize_t n =
        e->source.read_at(e->source.userdata, pos + done, dst + done, size - done);
    if (n < 0) {
      return n == -1011 && done ? (ssize_t)done : n;
    }
    if (!n) {
      break;
    }
    if ((size_t)n > size - done) {
      return -1;
    }
    done += n;
  }
  return (ssize_t)done;
}

/* Android 9 TinyCacheSource fills 2 KiB on a small miss, including a short
 * final packet. Preserve the cached prefix when a request spans the window.
 * File descriptors use positioned reads without the callback cache. */
static inline ssize_t __c_wave_read(AMediaExtractor *e, uint8_t *dst, size_t size,
                                    off64_t pos) {
  if (!e->source.read_at) {
    return pread64(e->fd, dst, size, pos);
  }
  size_t prefix = 0;
  if (pos >= e->cache_start && pos - e->cache_start < (off64_t)e->cached) {
    size_t offset = (size_t)(pos - e->cache_start);
    prefix = e->cached - offset;
    if (prefix > size) {
      prefix = size;
    }
    memcpy(dst, e->cache + offset, prefix);
    if (prefix == size) {
      return (ssize_t)size;
    }
    pos += prefix;
    dst += prefix;
    size -= prefix;
  }
  if (size >= sizeof e->cache) {
    ssize_t n = __c_wave_fill(e, dst, size, pos);
    return n < 0 ? n : (ssize_t)prefix + n;
  }
  ssize_t n = __c_wave_fill(e, e->cache, sizeof e->cache, pos);
  e->cached = 0;
  if (n <= 0) {
    return n < 0 ? n : (ssize_t)prefix;
  }
  e->cache_start = pos;
  e->cached = (size_t)n;
  if (size > e->cached) {
    size = e->cached;
  }
  memcpy(dst, e->cache, size);
  return (ssize_t)(prefix + size);
}

/* Keep complete PCM or G.711 frames within both the source and the RIFF chunk. */
static inline media_status_t __c_wave_open(AMediaExtractor *e, off64_t offset,
                                           off64_t length) {
  if (offset < 0 || length < 12 || offset > INT64_MAX - length) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  uint8_t h[16];
  if (__c_wave_read(e, h, 12, offset) != 12 || memcmp(h, "RIFF", 4) ||
      memcmp(h + 8, "WAVE", 4)) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  off64_t end = (off64_t)__c_wave_u32(h + 4) + 8;
  if (end > length) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  uint32_t channels = 0, rate = 0, width = 0, encoding = 0;
  off64_t pos = 12;
  while (end - pos >= 8) {
    if (__c_wave_read(e, h, 8, offset + pos) != 8) {
      return AMEDIA_ERROR_IO;
    }
    uint32_t size = __c_wave_u32(h + 4);
    pos += 8;
    if (size > end - pos) {
      return AMEDIA_ERROR_UNKNOWN;
    }
    if (!memcmp(h, "fmt ", 4)) {
      if (size < 16 || __c_wave_read(e, h, 16, offset + pos) != 16) {
        return AMEDIA_ERROR_UNKNOWN;
      }
      channels = __c_wave_u16(h + 2);
      rate = __c_wave_u32(h + 4);
      uint32_t bits = __c_wave_u16(h + 14);
      if (!channels || channels > 8 || !rate || rate > INT_MAX || !bits || bits > 32 ||
          bits % 8) {
        return AMEDIA_ERROR_UNKNOWN;
      }
      encoding = __c_wave_u16(h);
      /* RIFF tags 6 and 7 carry one A-law or mu-law codeword per sample. */
      if (encoding != 1 && !((encoding == 6 || encoding == 7) && bits == 8)) {
        return AMEDIA_ERROR_UNKNOWN;
      }
      width = bits / 8;
      if (__c_wave_u16(h + 12) != channels * width) {
        return AMEDIA_ERROR_UNKNOWN;
      }
    } else if (!memcmp(h, "data", 4) && width) {
      e->start = offset + pos;
      e->bytes = size - size % (channels * width);
      e->channels = channels;
      e->width = width;
      e->encoding = encoding;
      e->rate = rate;
      return AMEDIA_OK;
    }
    pos += (off64_t)size + (size & 1);
  }
  return AMEDIA_ERROR_UNKNOWN;
}

static inline media_status_t AMediaExtractor_setDataSourceFd(AMediaExtractor *e, int fd,
                                                             off64_t offset,
                                                             off64_t length) {
  if (e->width) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  e->fd = dup(fd);
  if (e->fd < 0) {
    return AMEDIA_ERROR_IO;
  }
  media_status_t status = __c_wave_open(e, offset, length);
  if (status != AMEDIA_OK) {
    close(e->fd);
    e->fd = -1;
  }
  return status;
}

static inline media_status_t
AMediaExtractor_setDataSourceCustom(AMediaExtractor *e, AMediaDataSource *source) {
  if (e->width || !source || !source->userdata || !source->read_at ||
      !source->get_size) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  /* Android 9 snapshots the callbacks. The caller still owns the userdata. */
  e->cached = 0;
  e->source = *source;
  ssize_t size = e->source.get_size(e->source.userdata);
  media_status_t status = __c_wave_open(e, 0, size == -1 ? INT64_MAX : size);
  if (status != AMEDIA_OK) {
    memset(&e->source, 0, sizeof e->source);
  }
  return status;
}

static inline size_t AMediaExtractor_getTrackCount(AMediaExtractor *e) {
  return e->width != 0;
}

static inline AMediaFormat *AMediaExtractor_getFileFormat(AMediaExtractor *e) {
  if (!e->width) {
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
  if (!e->width || index) {
    return NULL;
  }
  AMediaFormat *f = AMediaFormat_new();
  if (f) {
    const char *mime = e->encoding == 1 ? "audio/raw" : __c_g711_mime(e->encoding == 7);
    AMediaFormat_setString(f, "mime", mime);
    AMediaFormat_setInt32(f, "sample-rate", e->rate);
    AMediaFormat_setInt32(f, "channel-count", e->channels);
    AMediaFormat_setInt64(f, "durationUs", __c_wave_time(e, e->bytes));
    AMediaFormat_setInt32(f, "pcm-encoding", 2);
  }
  return f;
}

static inline media_status_t AMediaExtractor_selectTrack(AMediaExtractor *e,
                                                         size_t index) {
  if (!e->width || index) {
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
  if (!e->width || index) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  e->packet_size = 0;
  e->selected = 0;
  return AMEDIA_OK;
}

/* Android 9's WAV source limits both input and converted packets to 32 KiB. */
static inline uint32_t __c_wave_packet(AMediaExtractor *e) {
  if (!e->selected || e->cursor >= e->bytes) {
    return 0;
  }
  if (e->packet_size) {
    return e->packet_size;
  }
  uint32_t capacity = e->width == 1 ? 16384 : 32768;
  capacity -= capacity % (e->channels * e->width);
  uint32_t left = e->bytes - e->cursor;
  /* Metadata and repeated reads refer to the same packet until advance or seek. */
  if (!e->packet) {
    e->packet = malloc(capacity);
    if (!e->packet) {
      return 0;
    }
  }
  ssize_t count = __c_wave_read(e, e->packet, left < capacity ? left : capacity,
                                e->start + e->cursor);
  uint32_t frame = e->channels * e->width;
  if (count < (ssize_t)frame) {
    /* End of stream is sticky until the next seek or track selection. */
    e->cursor = e->bytes;
    return 0;
  }
  e->packet_size = (uint32_t)count - (uint32_t)count % frame;
  return e->packet_size;
}

static inline ssize_t AMediaExtractor_getSampleSize(AMediaExtractor *e) {
  uint32_t n = __c_wave_packet(e);
  if (!n) {
    return -1;
  }
  return e->encoding == 1 ? (ssize_t)(2 * (n / e->width)) : (ssize_t)n;
}

static inline ssize_t AMediaExtractor_readSampleData(AMediaExtractor *e, uint8_t *out,
                                                     size_t capacity) {
  ssize_t size = AMediaExtractor_getSampleSize(e);
  if (size < 0 || (size_t)size > capacity) {
    return -1;
  }
  uint32_t n = e->packet_size;
  const uint8_t *raw = e->packet;
  if (e->encoding != 1 || e->width == 2) {
    memcpy(out, raw, n);
    return size;
  }
  /* Return little-endian signed 16-bit samples, independent of host alignment. */
  for (uint32_t i = 0, j = 0; i < n; i += e->width, j += 2) {
    if (e->width == 1) {
      out[j] = 0;
      out[j + 1] = raw[i] ^ 128;
    } else {
      out[j] = raw[i + e->width - 2];
      out[j + 1] = raw[i + e->width - 1];
    }
  }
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
  e->packet_size = 0;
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
  e->packet_size = 0;
  if (time_us > __c_wave_time(e, e->bytes)) {
    e->cursor = e->bytes;
  } else {
    uint64_t frame = (uint64_t)time_us * e->rate / 1000000;
    e->cursor = (uint32_t)(frame * e->width * e->channels);
  }
  return __c_wave_packet(e) ? AMEDIA_OK : AMEDIA_ERROR_END_OF_STREAM;
}
#endif
