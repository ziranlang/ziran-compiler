/* Takes results and arguments that have other bits above the ones that count, from the
 * functions in leaves.c. */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>

int dirty_int(int);
unsigned dirty_unsigned(unsigned) __asm__("dirty_int");
short dirty_short(short);
unsigned short dirty_unsigned_short(unsigned short) __asm__("dirty_short");
signed char dirty_byte(signed char);
unsigned char dirty_unsigned_byte(unsigned char) __asm__("dirty_byte");
_Bool dirty_truth(_Bool) __asm__("dirty_byte");
float dirty_float(float);

typedef long Taken(int, unsigned, signed char, unsigned char, short, unsigned short,
                   int, unsigned, signed char, unsigned char, short, unsigned short);
long dirty_call(Taken *);
long dirty_variadic(long (*)(int, ...));

static const char letters[] = "abcdefghijklmnopqrstuvwxyz";
static long table[32];

static void results(int n, int (*through)(int),
                    unsigned (*unsigned_through)(unsigned)) {
  long wide = dirty_int(-n), wide_through = through(-n);
  unsigned long up = dirty_unsigned((unsigned)n) + 1ul,
                up_through = unsigned_through(7);
  printf("%ld %ld %lx %lx\n", wide, wide_through, up, up_through);
  printf("%c %c %c\n", letters[dirty_int(n)], letters[through(n)],
         letters[dirty_unsigned((unsigned)n) + 1]);
  table[unsigned_through((unsigned)n)] += 5;
  printf("%ld %d %d\n", table[n], dirty_int(n) == n, dirty_unsigned(3) < 4);
  printf("%d %d %d %d\n", dirty_short(-n), dirty_unsigned_short(65535), dirty_byte(-n),
         dirty_unsigned_byte(255));
  printf("%ld %lu %ld %lu\n", (long)dirty_short(-n),
         (unsigned long)dirty_unsigned_short(9), (long)dirty_byte(-n),
         (unsigned long)dirty_unsigned_byte(9));
  printf("%d %d %s\n", dirty_truth(n > 0), dirty_truth(n < 0),
         dirty_truth(n < 0) ? "wrong" : "right");
  printf("%g %g\n", dirty_float((float)n), (double)dirty_float(1) / 3);
  switch (dirty_int(n)) {
  case 3:
    printf("three\n");
    break;
  default:
    printf("another one\n");
  }
  for (int i = dirty_int(0); i < dirty_int(n); i++) {
    printf("%c", letters[i]);
  }
  printf("\n");
}

static long taken(int a, unsigned b, signed char c, unsigned char d, short e,
                  unsigned short f, int g, unsigned h, signed char i, unsigned char j,
                  short k, unsigned short l) {
  long sums = (long)a + c + e + g + i + k;
  unsigned long others = (unsigned long)b + d + f + h + j + l;
  printf("%d %u %d %d %d %d\n", a, b, c, d, e, f);
  printf("%d %u %d %d %d %d\n", g, h, i, j, k, l);
  printf("%ld %lu %c %c\n", sums, others, letters[a + 3], (letters + 3)[i]);
  return b + 1ul + (h + 1ul);
}

static long variadic(int count, ...) {
  long sum = count, index = 0;
  va_list list;
  va_start(list, count);
  for (int i = 0; i < count; i++) {
    if (i & 1) {
      sum = sum * 3 + va_arg(list, int);
    } else {
      index += va_arg(list, unsigned);
    }
  }
  va_end(list);
  return sum ^ index;
}

static jmp_buf back;

static void again(int n) {
  volatile int turns = 0;
  long wide = setjmp(back);
  printf("%ld %c\n", wide, letters[wide & 15]);
  if (turns++ < 2) {
    longjmp(back, dirty_int(-n * turns));
  }
}

int main(int argc, char **argv) {
  (void)argv;
  results(argc + 2, dirty_int, dirty_unsigned);
  printf("%lx\n", dirty_call(taken));
  printf("%lx\n", dirty_variadic(variadic));
  again(argc);
  return 0;
}
