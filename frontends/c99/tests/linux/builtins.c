/* GNU's builtins and the preprocessor. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__cplusplus) ? 1 : defined __x86_64__ && (4 > 3 ? 0x10u : -1) == 16
#define CONDITION "chosen"
#else
#error the condition is wrong
#endif
#if __has_include(<stdio.h>) && !__has_include("absent.h") && defined(__has_attribute)
#define HEADERS 1
#endif
#define SHOW(format, args...) printf(format "\n", ##args)
#define SHOW_ALL(format, ...) printf(format "\n", ##__VA_ARGS__)
#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
#define JOIN(a, b) a##b

/* Names of macros that find their arguments behind the replacement they came from. */
#define EMPTY
#define VERSION(a, b) a.b.0
#define HEADER(a) <lib/a/x.h>
#define MAJOR 3
#define NEGATIVE(a) -a
#define TEXTS(...) #__VA_ARGS__
#define TEXTS_AFTER(a, ...) #a ":" #__VA_ARGS__
#define TEXTS_NOW(...) TEXTS(__VA_ARGS__)
#define TEXTS_GNU(words...) #words
#define TWICE(x) ((x) * 2)
#define TWICE_NAME TWICE
#define TWICE_LATER TWICE_NAME
#define SELECTED(kind) JOIN(TWICE, kind)
#define NOTHING(word) 0
#define NOTHING_NAME NOTHING
#define SAME(a) a
#if NOTHING_NAME(c_static_assert) || !(0 || NOTHING_NAME(b) + TWICE_LATER(1) == 2)
#error "a name behind a name"
#endif
#if 'ab' != 24930 || 'abcde' != 'bcde'
#error "constants of several characters"
#endif

static int overflow(int a, int b) {
  int sum = 0;
  long product = 0;
  uint32_t difference = 0;
  int x = __builtin_add_overflow(a, b, &sum),
      y = __builtin_mul_overflow((long)a, 1l << 40, &product);
  int z = __builtin_sub_overflow((uint32_t)a, (uint32_t)b, &difference);
  printf("%d %d %d %d %ld %u\n", x, y, z, sum, product, difference);
  return x + y + z;
}

static __attribute__((noinline)) int below(uintptr_t above) {
  return (uintptr_t)__builtin_frame_address(0) <= above;
}

static void replaced_names(void) {
  int TWICE = 5, f = 7;
  SHOW("%d %d %d %d", TWICE_NAME(4), TWICE_LATER(4), SELECTED()(6), TWICE_LATER);
  SHOW("%d %d", SAME(TWICE)(3) + SAME(TWICE_NAME)(SAME(TWICE)(1)), SAME(TWICE) + f);
  SHOW("%s %s", TEXT(SAME(SAME)(0) + SAME), TEXT(TWICE_LATER + TWICE_NAME(1)));
  SHOW("%s", TEXT(TWICE_LATER EMPTY(4)));
#undef f
#define f(a) f(2 * (a))
#define g f
#define t(a) a
  SHOW("%s", TEXT(t(t(g)(0) + t)(1)));
  SHOW("%s", TEXT(g(g)(3) f));
#undef f
#undef g
#undef t
}

/* clang-format off */
static void texts(void) {
  puts(TEXT(VERSION(1, 2)) TEXT(HEADER(q)) TEXT(MAJOR.MAJOR));
  puts(TEXT(NEGATIVE(MAJOR)));
  puts(TEXT(f(MAJOR, 4) + MAJOR));
  puts(TEXT(a/**/b /* one */ c
            d));
  puts(TEXTS(a, b+c , "x\n"));
  puts(TEXTS_AFTER(1, 2,3) TEXTS_AFTER(1));
  puts(TEXTS_NOW(MAJOR,MAJOR -1));
  puts(TEXTS() TEXTS_GNU(p,q, r));
  puts(TEXT(TEXTS("a\"b\\", '"', c)));
  puts(TEXT(TEXT(MAJOR)));
  puts(TEXT(a EMPTY(b)) TEXT(a EMPTY b) TEXT(-EMPTY-) TEXT(a NOTHING_NAME (0) EMPTY));
}

/* clang-format on */

static void character_constants(void) {
  SHOW("%d %d %d %zu", 'ab', 'abcd', '\xff\xfe', sizeof 'ab');
  SHOW("%d %d", 'abcde', '\377');
}

static void flags(void) {
  static volatile bool held;
  static char small[2] = {0, 9};
  int first = __atomic_test_and_set(&held, __ATOMIC_ACQUIRE);
  int second = __atomic_test_and_set(&held, __ATOMIC_ACQUIRE);
  __atomic_clear(&held, __ATOMIC_RELEASE);
  SHOW("%d %d %d", first, second, held);
  first = __atomic_test_and_set(small, __ATOMIC_SEQ_CST);
  SHOW("%d %d %d", first, small[0], small[1]);
}

int main(void) {
  replaced_names();
  texts();
  character_constants();
  flags();
  volatile uint64_t n = 0x0123456789abcdef;
  volatile uint32_t m = 0x00f0f000;
  volatile double nan = NAN, inf = INFINITY, minus = -0.0, two = 2;
  printf("%s %d %s %d\n", CONDITION, HEADERS, TEXT(JOIN(a, __LINE__) + 1), JOIN(1, 2));
  SHOW("plain");
  SHOW_ALL("%d %d", 1, 2);
  printf("%x %llx %x\n", __builtin_bswap32(m), (unsigned long long)__builtin_bswap64(n),
         __builtin_bswap16((uint16_t)n));
  printf("%d %d %d %d %d %d\n", __builtin_clz(m), __builtin_clzll(n), __builtin_ctz(m),
         __builtin_ctzll(n), __builtin_popcount(m), __builtin_popcountll(n));
  overflow(2147483647, 1);
  overflow(5, -6);
  overflow(1 << 24, 3);
  printf("%d %d %d %d\n", isnan(nan), isinf(inf) != 0, isfinite(two),
         signbit(minus) != 0);
  printf("%.17g %g %g\n", sqrt(two), fabs(minus), copysign(two, minus));
  printf("%d %d\n", __builtin_expect(two > 1, 1), __builtin_constant_p(5));
  printf("%d\n", __builtin_choose_expr(1, 3, "text"));
  printf("%d\n", below((uintptr_t)__builtin_frame_address(0)));
  char to[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  char from[4] = {9, 8, 7, 6};
  memcpy(to + 2, from, 3);
  memset(to, 5, 2);
  printf("%d %d %d %d\n", to[0], to[2], to[4], to[5]);
  printf("%d\n", _Generic(two, double: 1, default: 2));
  __asm__ volatile("" ::: "memory");
  if (two > 3) {
    __builtin_unreachable();
  }
  return 0;
}
