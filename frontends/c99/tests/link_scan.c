/* Compile with -O2, then repeat with -DZIRAN_SCALAR_LINK_SCAN. */
#include "../link_scan.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  LinkScan scan = link_scanner();
  uint32_t keys[96];
  for (size_t i = 0; i < 96; i++) {
    keys[i] = i % 37;
  }
  /* Every starting alignment, partial vectors, repeated keys and misses. */
  for (size_t offset = 0; offset < 16; offset++) {
    for (size_t n = 0; n <= 96 - offset; n++) {
      for (uint32_t key = 0; key <= 37; key++) {
        assert(scan(keys + offset, n, key) == link_scan_c(keys + offset, n, key));
      }
    }
  }
  puts(scan == link_scan_c ? "C scan passed" : "AVX-512 scan passed");
  return 0;
}
