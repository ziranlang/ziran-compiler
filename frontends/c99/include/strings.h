#ifndef ZIRAN_STRINGS_H
#define ZIRAN_STRINGS_H
#include <string.h>
#include <__byte_ext.h>

static inline int ffsll(long long value) {
  unsigned long long bits = (unsigned long long)value;
  if (!bits) {
    return 0;
  }
  int index = 1;
  while (!(bits & 1ULL)) {
    bits >>= 1;
    index++;
  }
  return index;
}

static inline int ffsl(long value) {
  return ffsll(value);
}

static inline int ffs(int value) {
  return ffsll(value);
}
#endif
