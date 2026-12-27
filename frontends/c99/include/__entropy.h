#ifndef ZIRAN_C99_ENTROPY_H
#define ZIRAN_C99_ENTROPY_H
#include <errno.h>
#include <stdint.h>
#include <ziran_value.h>

/* The host random ID contains sixteen independent bytes in lowercase hex.
 * Consume them without borrowing state from the ISO C random generators. */
static inline int __c_entropy(void *buffer, size_t count) {
  unsigned char *dst = buffer;
  if (!dst && count) {
    errno = EFAULT;
    return -1;
  }
  while (count) {
    char *hex = zxv_utf8(zxv_random_id());
    if (!hex) {
      errno = ENOMEM;
      return -1;
    }
    for (int i = 0; i < 32 && count; i += 2) {
      int a = hex[i], b = hex[i + 1];
      *dst++ = (a <= '9' ? a - '0' : a - 'a' + 10) * 16 +
               (b <= '9' ? b - '0' : b - 'a' + 10);
      --count;
    }
    free(hex);
  }
  return 0;
}

static inline void arc4random_buf(void *buffer, size_t count) {
  if (__c_entropy(buffer, count)) {
    abort();
  }
}

static inline uint32_t arc4random(void) {
  uint32_t value;
  arc4random_buf(&value, sizeof value);
  return value;
}

static inline uint32_t arc4random_uniform(uint32_t upper) {
  if (upper < 2) {
    return 0;
  }
  /* Reject the partial interval so every residue has equal weight. */
  uint32_t minimum = (uint32_t)(0u - upper) % upper;
  uint32_t value;
  do {
    value = arc4random();
  } while (value < minimum);
  return value % upper;
}

static inline int getentropy(void *buffer, size_t count) {
  if (count > 256) {
    errno = EIO;
    return -1;
  }
  return __c_entropy(buffer, count);
}
#endif
