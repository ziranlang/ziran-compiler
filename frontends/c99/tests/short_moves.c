/* Copies, fills and comparisons of every short length, also where the ranges overlap.
 */
#include <stdio.h>
#include <string.h>
#include <ziran.h>

static unsigned char bytes[400], wanted[400];

static struct {
  char text[70];
  zx_value value;
} from, to;

static void reset(void) {
  for (int i = 0; i < 400; i++) {
    bytes[i] = wanted[i] = (unsigned char)(i * 7 + 3);
  }
}

static int same(void) {
  for (int i = 0; i < 400; i++) {
    if (bytes[i] != wanted[i]) {
      return 0;
    }
  }
  return 1;
}

int main(void) {
  int wrong = 0;
  for (int n = 0; n <= 130; n++) {
    for (int shift = -70; shift <= 70; shift += 1 + (shift > 20)) {
      for (int at = 90; at < 94; at++) {
        reset();
        for (int i = 0; i < n; i++) {
          wanted[at + shift + i] = (unsigned char)((at + i) * 7 + 3);
        }
        memmove(bytes + at + shift, bytes + at, (size_t)n);
        wrong += !same();
      }
    }
    reset();
    for (int i = 0; i < n; i++) {
      wanted[91 + i] = 0xa5;
    }
    memset(bytes + 91, 0x1a5, (size_t)n);
    wrong += !same();
    reset();
    memcpy(bytes + 201, bytes + 3, (size_t)n);
    wrong += memcmp(bytes + 201, bytes + 3, (size_t)n) != 0;
    for (int i = 0; i < n; i++) {
      bytes[201 + i]++;
      int up = bytes[201 + i] > bytes[3 + i];
      wrong += (memcmp(bytes + 201, bytes + 3, (size_t)n) > 0) != up;
      wrong += (memcmp(bytes + 3, bytes + 201, (size_t)n) < 0) != up;
      bytes[201 + i]--;
    }
  }
  /* A copy of any length brings the dynamic values in it. */
  for (int n = 0; n < 8; n++) {
    from.value = zxv_number(n + 0.5);
    size_t size = sizeof from.value + (size_t)n;
    memcpy((char *)&to.value - n, (char *)&from.value - n, size);
    wrong += zxv_as_number(to.value) != n + 0.5;
  }
  printf("%d wrong\n", wrong);
  return 0;
}
