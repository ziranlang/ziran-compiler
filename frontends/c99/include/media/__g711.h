#ifndef ZIRAN_C99_MEDIA_G711_H
#define ZIRAN_C99_MEDIA_G711_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

static inline const char *__c_g711_mime(bool mulaw) {
  return mulaw ? "audio/g711-mlaw" : "audio/g711-alaw";
}

/* G.711 transmits a sign, a logarithmic segment and a four-bit interval.
 * Undo the wire inversion, then reconstruct the midpoint of that interval. */
static inline int __c_g711_linear(uint8_t code, bool mulaw) {
  unsigned value = code ^ (mulaw ? 255 : 85);
  unsigned segment = (value >> 4) & 7;
  int step = value & 15;
  int magnitude;
  if (mulaw) {
    magnitude = ((132 + 8 * step) << segment) - 132;
    return (value & 128) ? -magnitude : magnitude;
  }
  magnitude = 8 + 16 * step;
  if (segment) {
    magnitude = (magnitude + 256) << (segment - 1);
  }
  return (value & 128) ? magnitude : -magnitude;
}

static inline void __c_g711_pcm(uint8_t *dst, const uint8_t *src, size_t count,
                                bool mulaw) {
  for (size_t i = 0; i < count; ++i) {
    uint16_t sample = (uint16_t)__c_g711_linear(src[i], mulaw);
    dst[i * 2] = (uint8_t)sample;
    dst[i * 2 + 1] = (uint8_t)(sample >> 8);
  }
}
#endif
