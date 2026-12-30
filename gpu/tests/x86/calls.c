/* Many arguments of every type, calls through pointers and back, and frames of all
 * sizes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double mix(int a, double b, float c, long long d, unsigned char e, double f,
                  int g, float h, unsigned long long i, short j) {
  return a + b * 2 + c * 3 + (double)d * 4 + e * 5 + f * 6 + g * 7 + h * 8 +
         (double)i * 9 + j * 10;
}

static int twice(int x) {
  return 2 * x;
}

static int apply(int (*f)(int), int x) {
  return f(x) + f(x + 1);
}

static int compare(const void *a, const void *b) {
  return *(const int *)a - *(const int *)b;
}

#define FRAME(size)                                                                    \
  static int frame##size(int x) {                                                      \
    unsigned char room[size];                                                          \
    int sum = 0;                                                                       \
    memset(room, 0, sizeof room);                                                      \
    room[size - 1] = (unsigned char)x;                                                 \
    room[size / 2] ^= 3;                                                               \
    for (int i = 0; i < size; i++)                                                     \
      sum += room[i];                                                                  \
    return sum + (x > 0 ? frame##size(x - 1) : 0);                                     \
  }

FRAME(1)
FRAME(4) FRAME(7) FRAME(8) FRAME(13) FRAME(16) FRAME(24) FRAME(31) FRAME(48) FRAME(100)
    FRAME(128) FRAME(129) FRAME(200) FRAME(4000) FRAME(70000)
    /* A frame starts with zeros wherever nothing was written. */
    static int half_set(int n) {
  int cells[40] = {1, 2, 3};
  if (n) {
    cells[n] = n;
  }
  int sum = 0;
  for (int i = 0; i < 40; i++) {
    sum = sum * 3 + cells[i];
  }
  return sum;
}

static int text(char *to, double value) {
  return snprintf(to, 40, "%.3f|%d", value, (int)value);
}

static float globals[4] = {1.5f, 2.5f};
static long long counter = 1LL << 40;
static double total;
static unsigned flags = 0xfffffff0u;

static void count(int by) {
  counter += by;
  total += by * 0.5;
  flags += (unsigned)by;
  globals[by & 3] += (float)by;
}

int main(void) {
  char line[40];
  int numbers[50];
  printf("%f\n", mix(-1, 2.5, 3.25f, -4, 250, 6.5, 7, 8.125f, 1ULL << 40, -10));
  printf("%d %d\n", apply(twice, 20), apply(half_set, 5));
  for (int i = 0; i < 50; i++) {
    numbers[i] = (i * 7919) % 101 - 50;
  }
  qsort(numbers, 50, sizeof *numbers, compare);
  printf("%d %d %d\n", numbers[0], numbers[25], numbers[49]);
  printf("%d %d %d %d %d %d %d %d\n", frame1(5), frame4(5), frame7(5), frame8(5),
         frame13(5), frame16(5), frame24(5), frame31(5));
  printf("%d %d %d %d %d %d %d\n", frame48(5), frame100(5), frame128(5), frame129(5),
         frame200(5), frame4000(5), frame70000(5));
  printf("%d %s\n", text(line, 1234.5678), line);
  for (int i = -20; i < 100; i++) {
    count(i);
  }
  printf("%lld %f %u %f %f\n", counter, total, flags, globals[1], globals[3]);
  char *heap = malloc(100000);
  memset(heap, 7, 100000);
  memmove(heap + 3, heap, 50000);
  heap[77] = 1;
  int sum = 0;
  for (int i = 0; i < 100000; i++) {
    sum += heap[i];
  }
  free(heap);
  printf("%d\n", sum);
  return sum & 63;
}
