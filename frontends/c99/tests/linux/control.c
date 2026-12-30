/* Statements: loops, switch, goto, arrays of variable length, GNU's expressions. */
#include <stdio.h>
#include <string.h>

static int classify(long n) {
  switch (n) {
  case 0:
    return 10;
  case 1 ... 5:
    n += 100;
  case 6:
    return (int)n;
  default:
    return -1;
  case -3:
    break;
  case 0x7fffffffffffffff:
    return 77;
  }
  return 5;
}

static int copy(char *to, const char *from, int count) {
  int n = (count + 7) / 8, turns = 0;
  switch (count % 8) {
  case 0:
    do {
      *to++ = *from++;
    case 7:
      *to++ = *from++;
    case 6:
      *to++ = *from++;
    case 5:
      *to++ = *from++;
    case 4:
      *to++ = *from++;
    case 3:
      *to++ = *from++;
    case 2:
      *to++ = *from++;
    case 1:
      *to++ = *from++;
      turns++;
    } while (--n > 0);
  }
  return turns;
}

static int jumps(int n) {
  int seen = 0;
again:
  seen++;
  for (int i = 0;; i++) {
    if (i == 3) {
      continue;
    }
    while (1) {
      if (i > n) {
        goto out;
      }
      if (seen < 4 && i == 2) {
        goto again;
      }
      break;
    }
    do {
      seen += 10;
      if (i & 1) {
        continue;
      }
      seen++;
    } while (0);
  }
out:
  return seen;
}

static long variable(int n) {
  long total = 0;
  for (int k = 0; k < 20000; k++) {
    int count = n + k % 5;
    long values[count];
    for (int i = 0; i < count; i++) {
      values[i] = i * k;
    }
    if (k % 7 == 0) {
      continue;
    }
    if (k % 2) {
      char text[count * 50 + 1];
      memset(text, 'x', (size_t)count * 50);
      text[count * 50] = 0;
      double other[count];
      other[count - 1] = values[count - 1];
      total += (long)strlen(text) + (long)other[count - 1];
    }
    total += values[count / 2];
  }
  return total;
}

static int calls;

static int next(int n) {
  calls++;
  return n;
}

#define MAX(a, b)                                                                      \
  ({                                                                                   \
    __typeof__(a) x_ = (a);                                                            \
    __typeof__(b) y_ = (b);                                                            \
    x_ > y_ ? x_ : y_;                                                                 \
  })

int main(void) {
  printf("%d %d %d %d %d %d\n", classify(0), classify(3), classify(6), classify(9),
         classify(-3), classify(0x7fffffffffffffff));
  char to[32] = {0};
  printf("%d %s\n", copy(to, "twenty characters...", 20), to);
  printf("%d %d\n", jumps(5), jumps(0));
  printf("%ld\n", variable(5));
  int a = next(0) ?: next(4), b = next(6) ?: next(7);
  printf("%d %d %d\n", a, b, calls);
  calls = 0;
  int c = next(0) && next(1), d = next(2) || next(3);
  printf("%d %d %d\n", c, d, calls);
  printf("%d %g\n", MAX(next(3), 2), MAX(1.5, 2));
  int e = (next(1), next(8));
  e = e > 7 ? next(1) ? 11 : 12 : 13;
  printf("%d %d\n", e, calls);
  int out = ({
              int in = 3;
              in *= in;
              in;
            }) +
            1;
  printf("%d\n", out);
  if (0) {
  never:
    printf("goto\n");
    return 0;
  }
  goto never;
}
