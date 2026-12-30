#include <stdio.h>
#include <string.h>
#include <ziran.h>
static unsigned state[9];
static unsigned char text[64 * 5 + 1];
static void start(void) {
  static const unsigned first[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(state, first, sizeof first);
}
static void show(void) {
  for (int i = 0; i < 9; i++) printf("%08x", state[i]);
  printf("\n");
}
int main(void) {
  start();
  memcpy(text, "abc\x80", 4);
  text[63] = 24;
  __c_sha256_blocks(state, text, 1);
  show();
  for (int i = 0; i < 321; i++) text[i] = (unsigned char)(i * 7);
  start();
  __c_sha256_blocks(state, text + 1, 5);
  show();
  start();
  for (int i = 0; i < 5; i++) __c_sha256_blocks(state, text + 1 + i * 64, 1);
  show();
  __c_sha256_blocks(state, (void *)-64, 0);
  show();
  return 0;
}
