#ifndef ZIRAN_C99_MEDIA_NDK_MEDIA_CODEC_H
#define ZIRAN_C99_MEDIA_NDK_MEDIA_CODEC_H
#include <media/NdkMediaFormat.h>
#include <media/__g711.h>
#include <__file_types.h>
#include <__ssize.h>
#include <strings.h>
#include <__clock_wait.h>
#include <errno.h>

typedef struct ANativeWindow ANativeWindow;
typedef struct AMediaCrypto AMediaCrypto;

typedef struct AMediaCodecBufferInfo {
  int32_t offset, size;
  int64_t presentationTimeUs;
  uint32_t flags;
} AMediaCodecBufferInfo;

enum {
  AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG = 2,
  AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM = 4,
  AMEDIACODEC_BUFFER_FLAG_PARTIAL_FRAME = 8,
  AMEDIACODEC_CONFIGURE_FLAG_ENCODE = 1,
  AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED = -3,
  AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED = -2,
  AMEDIACODEC_INFO_TRY_AGAIN_LATER = -1
};

static inline bool AMediaCodecActionCode_isRecoverable(int32_t action) {
  return action == 2;
}

static inline bool AMediaCodecActionCode_isTransient(int32_t action) {
  return action == 1;
}

/* API 28 synchronous G.711 codecs have separate four-buffer input and
 * output ports. The dequeue order need not match the numerical indices. */
enum { __C_CODEC_SLOTS = 4, __C_G711_PACKET = 8192, __C_G711_MAX = 16384 };

enum { __C_CODEC_FREE, __C_CODEC_CLIENT, __C_CODEC_QUEUED };

typedef struct __c_codec_port {
  unsigned state[__C_CODEC_SLOTS];
  AMediaCodecBufferInfo info[__C_CODEC_SLOTS];
  size_t queue[__C_CODEC_SLOTS];
  size_t head, count;
} __c_codec_port;

typedef struct AMediaCodec {
  bool mulaw, configured, eos, announce;
  int32_t channels, rate, capacity;
  uint8_t *storage;
  __c_codec_port input, output;
} AMediaCodec;

static inline const char *__c_codec_name(bool mulaw) {
  return mulaw ? "OMX.google.g711.mlaw.decoder" : "OMX.google.g711.alaw.decoder";
}

static inline AMediaCodec *__c_codec_create(const char *name, bool by_type) {
  for (int law = 0; name && law < 2; ++law) {
    if (by_type ? !strcasecmp(name, __c_g711_mime(law))
                : !strcmp(name, __c_codec_name(law))) {
      AMediaCodec *c = calloc(1, sizeof *c);
      if (c) {
        c->mulaw = law;
      }
      return c;
    }
  }
  return NULL;
}

static inline AMediaCodec *AMediaCodec_createDecoderByType(const char *mime) {
  return __c_codec_create(mime, true);
}

static inline AMediaCodec *AMediaCodec_createCodecByName(const char *name) {
  return __c_codec_create(name, false);
}

static inline media_status_t AMediaCodec_getName(AMediaCodec *c, char **out) {
  if (!c || !out) {
    return AMEDIA_ERROR_INVALID_PARAMETER;
  }
  const char *name = __c_codec_name(c->mulaw);
  *out = __c_media_copy(name, strlen(name) + 1);
  return *out ? AMEDIA_OK : AMEDIA_ERROR_UNKNOWN;
}

static inline void AMediaCodec_releaseName(AMediaCodec *c, char *name) {
  (void)c;
  free(name);
}

static inline media_status_t
AMediaCodec_configure(AMediaCodec *c, const AMediaFormat *format,
                      ANativeWindow *surface, AMediaCrypto *crypto, uint32_t flags) {
  if (!c || !format || c->configured || surface || crypto || flags) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  AMediaFormat *f = (AMediaFormat *)format;
  __c_media_entry *mime = __c_media_get(f, "mime", __C_MEDIA_STRING);
  int32_t rate = 8000, channels, capacity = __C_G711_PACKET;
  AMediaFormat_getInt32(f, "sample-rate", &rate);
  AMediaFormat_getInt32(f, "max-input-size", &capacity);
  if (!mime || strcasecmp(mime->data, __c_g711_mime(c->mulaw)) ||
      !AMediaFormat_getInt32(f, "channel-count", &channels) || channels < 1 ||
      channels > 2 || rate < 1 || capacity > __C_G711_MAX) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  c->channels = channels;
  c->rate = rate;
  c->capacity = capacity < __C_G711_PACKET ? __C_G711_PACKET : capacity;
  c->configured = true;
  return AMEDIA_OK;
}

static inline AMediaFormat *__c_codec_format(AMediaCodec *c, bool input) {
  if (!c->configured) {
    return NULL;
  }
  AMediaFormat *f = AMediaFormat_new();
  if (f) {
    AMediaFormat_setString(f, "mime", input ? __c_g711_mime(c->mulaw) : "audio/raw");
    AMediaFormat_setInt32(f, "sample-rate", c->rate);
    AMediaFormat_setInt32(f, "channel-count", c->channels);
    AMediaFormat_setInt32(f, "pcm-encoding", 2);
    if (input) {
      AMediaFormat_setInt32(f, "max-input-size", c->capacity);
    }
  }
  return f;
}

static inline AMediaFormat *AMediaCodec_getInputFormat(AMediaCodec *c) {
  return __c_codec_format(c, true);
}

static inline AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *c) {
  return __c_codec_format(c, false);
}

static inline AMediaFormat *AMediaCodec_getBufferFormat(AMediaCodec *c, size_t i) {
  if (!c->storage || i >= __C_CODEC_SLOTS || c->output.state[i] != __C_CODEC_CLIENT) {
    return NULL;
  }
  return __c_codec_format(c, false);
}

static inline media_status_t AMediaCodec_flush(AMediaCodec *c) {
  if (!c->storage) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  memset(&c->input, 0, sizeof c->input);
  memset(&c->output, 0, sizeof c->output);
  c->eos = false;
  return AMEDIA_OK;
}

static inline media_status_t AMediaCodec_start(AMediaCodec *c) {
  if (!c->configured || c->storage) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  c->storage = malloc(__C_CODEC_SLOTS * (c->capacity + 2 * __C_G711_MAX));
  if (!c->storage) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  c->announce = true;
  return AMediaCodec_flush(c);
}

static inline media_status_t AMediaCodec_stop(AMediaCodec *c) {
  free(c->storage);
  c->storage = NULL;
  c->configured = false;
  return AMEDIA_OK;
}

static inline media_status_t AMediaCodec_delete(AMediaCodec *c) {
  if (c) {
    AMediaCodec_stop(c);
    free(c);
  }
  return AMEDIA_OK;
}

static inline int __c_codec_free_slot(__c_codec_port *port) {
  for (int i = 0; i < __C_CODEC_SLOTS; ++i) {
    if (port->state[i] == __C_CODEC_FREE) {
      return i;
    }
  }
  return -1;
}

static inline void __c_codec_push(__c_codec_port *port, size_t i) {
  port->state[i] = __C_CODEC_QUEUED;
  port->queue[(port->head + port->count) % __C_CODEC_SLOTS] = i;
  ++port->count;
}

static inline void __c_codec_pop(__c_codec_port *port, unsigned state) {
  port->state[port->queue[port->head]] = state;
  port->head = (port->head + 1) % __C_CODEC_SLOTS;
  --port->count;
}

static inline uint8_t *__c_codec_output(AMediaCodec *c, size_t i) {
  return c->storage + __C_CODEC_SLOTS * c->capacity + i * (2 * __C_G711_MAX);
}

/* A held output must stay readable until release. When all outputs are in
 * use the input queue retains packets, including a possible trailing EOS. */
static inline void __c_codec_pump(AMediaCodec *c) {
  __c_codec_port *in = &c->input, *out = &c->output;
  while (in->count) {
    int dst = __c_codec_free_slot(out);
    if (dst < 0) {
      break;
    }
    size_t src = in->queue[in->head];
    AMediaCodecBufferInfo *a = &in->info[src], *b = &out->info[dst];
    bool eos = (a->flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
    if (a->size || eos) {
      b->offset = 0;
      b->size = 2 * a->size;
      b->presentationTimeUs = a->presentationTimeUs;
      b->flags = a->size ? 0 : AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM;
      __c_g711_pcm(__c_codec_output(c, dst), c->storage + src * c->capacity + a->offset,
                   a->size, c->mulaw);
      __c_codec_push(out, dst);
    }
    if (a->size && eos) {
      a->size = 0;
    } else {
      __c_codec_pop(in, __C_CODEC_FREE);
    }
  }
}

/* A synchronous decoder has already processed all available input at each
 * queue or release. With no ready buffers, honor the requested wait. */
static inline bool __c_codec_wait(int64_t timeout) {
  if (!timeout) {
    return false;
  }
  int64_t us = timeout < 0 ? 1000 : timeout;
  struct timespec delay = {us / 1000000, (us % 1000000) * 1000};
  while (nanosleep(&delay, &delay) < 0 && errno == EINTR) {
  }
  return timeout < 0;
}

static inline ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *c, int64_t timeout) {
  do {
    if (!c->storage) {
      return AMEDIA_ERROR_UNKNOWN;
    }
    int i = __c_codec_free_slot(&c->input);
    if (i >= 0 && !c->eos) {
      c->input.state[i] = __C_CODEC_CLIENT;
      return i;
    }
  } while (__c_codec_wait(timeout));
  return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
}

static inline uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *c, size_t i,
                                                  size_t *size) {
  if (!c->storage || i >= __C_CODEC_SLOTS || c->input.state[i] != __C_CODEC_CLIENT) {
    return NULL;
  }
  if (size) {
    *size = c->capacity;
  }
  return c->storage + i * c->capacity;
}

static inline media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *c, size_t i,
                                                          off_t offset, size_t size,
                                                          uint64_t time,
                                                          uint32_t flags) {
  if (!c->storage || i >= __C_CODEC_SLOTS || c->input.state[i] != __C_CODEC_CLIENT ||
      c->eos || offset < 0 || offset > c->capacity ||
      size > (size_t)(c->capacity - offset)) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  AMediaCodecBufferInfo *packet = &c->input.info[i];
  packet->offset = (int32_t)offset;
  packet->size = (int32_t)size;
  packet->presentationTimeUs = (int64_t)time;
  packet->flags = flags;
  c->eos = (flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
  __c_codec_push(&c->input, i);
  __c_codec_pump(c);
  return AMEDIA_OK;
}

static inline ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *c,
                                                      AMediaCodecBufferInfo *info,
                                                      int64_t timeout) {
  do {
    if (!c->storage || !info) {
      return AMEDIA_ERROR_UNKNOWN;
    }
    if (c->output.count) {
      if (c->announce) {
        c->announce = false;
        return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED;
      }
      size_t i = c->output.queue[c->output.head];
      *info = c->output.info[i];
      __c_codec_pop(&c->output, __C_CODEC_CLIENT);
      return (ssize_t)i;
    }
  } while (__c_codec_wait(timeout));
  return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
}

static inline uint8_t *AMediaCodec_getOutputBuffer(AMediaCodec *c, size_t i,
                                                   size_t *size) {
  if (!c->storage || i >= __C_CODEC_SLOTS || c->output.state[i] != __C_CODEC_CLIENT) {
    return NULL;
  }
  if (size) {
    *size = c->output.info[i].size;
  }
  return __c_codec_output(c, i);
}

static inline media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *c, size_t i,
                                                             bool render) {
  (void)render;
  if (!c->storage || i >= __C_CODEC_SLOTS || c->output.state[i] != __C_CODEC_CLIENT) {
    return AMEDIA_ERROR_UNKNOWN;
  }
  c->output.state[i] = __C_CODEC_FREE;
  __c_codec_pump(c);
  return AMEDIA_OK;
}
#endif
