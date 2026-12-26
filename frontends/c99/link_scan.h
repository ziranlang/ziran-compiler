#ifndef ZIRAN_C99_LINK_SCAN_H
#define ZIRAN_C99_LINK_SCAN_H

#include <stddef.h>
#include <stdint.h>

typedef size_t (*LinkScan)(const uint32_t *, size_t, uint32_t);

static size_t link_scan_c(const uint32_t *keys, size_t count, uint32_t key) {
  size_t i = 0;
  while (i < count && keys[i] != key) {
    i++;
  }
  return i;
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) &&                \
    !defined(_MSC_VER) && !defined(ZIRAN_SCALAR_LINK_SCAN)
/* Zen 5 can compare a full cache line at once. The memory operand describes
 * exactly the 16 readable keys, including when resuming after a collision. */
__attribute__((target("avx512f"))) static size_t
link_scan_avx512(const uint32_t *keys, size_t count, uint32_t key) {
  size_t i = 0;
  typedef uint32_t Lanes __attribute__((vector_size(64)));
  Lanes needle;
  __asm__("vpbroadcastd %1, %0" : "=v"(needle) : "r"(key));
  while (count - i >= 16) {
    unsigned mask;
    __asm__("vpcmpeqd %1, %2, %%k1\n\t"
            "kmovw %%k1, %k0"
            : "=r"(mask)
            : "m"(*(const uint32_t(*)[16])(keys + i)), "v"(needle)
            : "k1");
    if (mask) {
      return i + __builtin_ctz(mask);
    }
    i += 16;
  }
  return i + link_scan_c(keys + i, count - i, key);
}

#define ZIRAN_HAS_LINK_SCAN_AVX512 1
#endif

static LinkScan link_scanner(void) {
#ifdef ZIRAN_HAS_LINK_SCAN_AVX512
  if (__builtin_cpu_supports("avx512f")) {
    return link_scan_avx512;
  }
#endif
  return link_scan_c;
}
#endif
