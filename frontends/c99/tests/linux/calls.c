/* How arguments and results travel: structs of every class, `...`, function pointers.
 */
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  char c[3];
} Three;

typedef struct {
  int a;
  float b;
} Mixed;

typedef struct {
  double x, y;
} Point;

typedef struct {
  float x, y, z;
} Three_floats;

typedef struct {
  long a;
  double b;
} Both;

typedef struct {
  double b;
  int a;
} Turned;

typedef struct {
  long a, b, c;
} Large;

typedef struct {
  char text[17];
} Seventeen;

typedef union {
  long l;
  double d;
} Either;

typedef struct {
  struct {
    short s;
  } in[2];

  float f;
} Nested;

static Three three(Three t, int n) {
  t.c[n]++;
  return t;
}

static Mixed mixed(Mixed m) {
  return (Mixed){m.a * 2, m.b / 2};
}

static Point point(Point a, Point b) {
  return (Point){a.x + b.y, a.y - b.x};
}

static Three_floats floats(Three_floats f, float by) {
  f.x *= by;
  f.z += by;
  return f;
}

static Both both(int before, Both b) {
  b.a += before;
  b.b = -b.b;
  return b;
}

static Turned turned(Turned t) {
  t.a = -t.a;
  return t;
}

static Large large(Large l, long by) {
  l.b += by;
  return l;
}

static Seventeen seventeen(Seventeen s) {
  s.text[16] = 0;
  s.text[0] = 'S';
  return s;
}

static Either either(Either e) {
  e.l++;
  return e;
}

static Nested nested(Nested n) {
  n.in[1].s = n.in[0].s;
  return n;
}

/* More than the registers hold. */
static double many(int a, double b, long c, float d, short e, char f, Both g, Point h,
                   long i, Large j, double k, unsigned char l, double m, double n,
                   double o, double p) {
  return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g.a * 7 + g.b * 8 + h.x * 9 +
         h.y * 10 + i * 11 + j.a * 12 + j.c * 13 + k * 14 + l * 15 + m + n * 2 + o * 3 +
         p * 4;
}

static double sum(const char *kinds, ...) {
  va_list list, again;
  va_start(list, kinds);
  va_copy(again, list);
  double total = 0;
  for (int turn = 0; turn < 2; turn++) {
    va_list *from = turn ? &again : &list;
    for (const char *k = kinds; *k; k++) {
      switch (*k) {
      case 'i':
        total += va_arg(*from, int);
        break;
      case 'l':
        total += va_arg(*from, long);
        break;
      case 'd':
        total += va_arg(*from, double);
        break;
      case 's':
        total += strlen(va_arg(*from, const char *));
        break;
      case 'b': {
        Both b = va_arg(*from, Both);
        total += b.a + b.b;
        break;
      }
      case 'p': {
        Point p = va_arg(*from, Point);
        total += p.x * p.y;
        break;
      }
      case 'L':
        total += va_arg(*from, Large).b;
        break;
      case 'm':
        total += va_arg(*from, Mixed).b;
        break;
      }
    }
    total *= 2;
  }
  va_end(again);
  va_end(list);
  return total;
}

static int print(char *to, size_t size, const char *format, ...) {
  va_list list;
  va_start(list, format);
  int n = vsnprintf(to, size, format, list);
  va_end(list);
  return n;
}

typedef int (*Compare)(const void *, const void *);

static int less(const void *a, const void *b) {
  return *(const int *)a - *(const int *)b;
}

static int more(const void *a, const void *b) {
  return -less(a, b);
}

static Compare choose(int up) {
  return up ? less : &more;
}

static double (*const functions[])(double) = {sin, sqrt, &fabs};

static unsigned char narrow(int x) {
  return x;
}

static signed char low(int x) {
  return x;
}

static _Bool truth(int x) {
  return x & 2;
}

static long recursive(int n) {
  return n < 2 ? n : recursive(n - 1) + recursive(n - 2);
}

static jmp_buf place;

static _Noreturn void jump(int code) {
  longjmp(place, code);
}

/* The structs still go through registers when those of the other class ran out. */
__attribute__((noinline)) static double after_integers(long a, long b, long c, long d,
                                                       long e, long f, long g, long h,
                                                       Point p, Mixed m) {
  return (double)(a + b + c + d + e + f + g + h) * p.x - p.y + m.a * m.b;
}

__attribute__((noinline)) static double after_floats(double a, double b, double c,
                                                     double d, double e, double f,
                                                     double g, double h, double i,
                                                     double j, Three t, Both both) {
  return a + b + c + d + e + f + g + h * i * j + t.c[2] + (double)both.a / both.b;
}

__attribute__((noinline)) static long digits(long a, long b, long c, long d, long e,
                                             long f) {
  return a + 10 * b + 100 * c + 1000 * d + 10000 * e + 100000 * f;
}

/* Every register that need not be preserved gets a parameter here, and some of them
 * change places. */
__attribute__((noinline)) static long nine(long a, long b, long c, long d, long e,
                                           long f, long g, long h, long i) {
  i ^= g;
  h ^= a;
  f += b;
  return digits(i, h, f, d, c, e);
}

int main(void) {
  Three t = three((Three){{1, 2, 3}}, 1);
  Mixed m = mixed((Mixed){21, 5});
  Point p = point((Point){1, 2}, (Point){3, 4});
  Three_floats f = floats((Three_floats){1, 2, 3}, 1.5f);
  Both b = both(3, (Both){4, 5});
  Turned u = turned((Turned){1.25, 9});
  Large l = large((Large){1, 2, 3}, 40);
  Seventeen s = seventeen((Seventeen){"abcdefghijklmnop"});
  printf("%d%d%d %d %g %g %g\n", t.c[0], t.c[1], t.c[2], m.a, m.b, p.x, p.y);
  printf("%g %g %g %ld %g %g %d\n", f.x, f.y, f.z, b.a, b.b, u.b, u.a);
  printf("%ld %ld %ld %s\n", l.a, l.b, l.c, s.text);
  printf("%ld %d\n", either((Either){.l = 41}).l,
         nested((Nested){{{7}, {8}}, 1}).in[1].s);
  printf("%g\n", large((Large){1, 2, 3}, 5).b + both(1, both(2, b)).b);
  printf("%.17g\n", many(1, 2, 3, 4, 5, 6, b, p, 7, l, 8, 9, 10, 11, 12, 13));
  printf("%.17g\n", sum("ildsbpLmdddddddiiiii", -1, 1l << 40, 0.5, "four", b, p, l, m,
                        1., 2., 3., 4., 5., 6., 7., 1, 2, 3, 4, 5));
  printf("%g %g\n", after_integers(1, 2, 3, 4, 5, 6, 7, 8, (Point){0.5, 3}, m),
         after_floats(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, t, b));
  char text[64];
  printf("%d",
         print(text, sizeof text, "%s %d %c %.3f %lx", "text", -5, 'x', 2.5f, ~0ul));
  printf(" %s\n", text);
  int numbers[] = {5, -3, 9, 0, 22, 7};
  for (int up = 0; up < 2; up++) {
    qsort(numbers, sizeof numbers / sizeof *numbers, sizeof *numbers, choose(up));
    printf("%d %d %d\n", numbers[0], numbers[3], numbers[5]);
  }
  printf("%.10f %.10f %.10f\n", functions[0](1), functions[1](2), (*functions[2])(-3));
  int (*pointer)(int) = (int (*)(int))(void *)truth;
  printf("%d %d %d %d\n", narrow(511), low(255), truth(7), truth(4));
  printf("%ld %d\n", recursive(20), pointer != NULL);
  volatile int tries = 0;
  int code = setjmp(place);
  if (code < 3) {
    tries++;
    jump(code + 1);
  }
  printf("%d %d\n", code, tries);
  printf("%ld\n", nine(1, 2, 3, 4, 5, 6, 7, 8, 9));
  return 0;
}
