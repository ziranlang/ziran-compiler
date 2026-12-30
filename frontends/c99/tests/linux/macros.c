/* What macros expand to: ##, #, empty arguments, words of C as names, calls that a
 * replacement begins. */
#define _Noreturn
#define __STDC_FORMAT_MACROS
#include <inttypes.h>
#include <stdio.h>
#include <wchar.h>

#define TEXT_(...) #__VA_ARGS__
#define TEXT(...) TEXT_(__VA_ARGS__)
#define SHOW(...) puts(TEXT(__VA_ARGS__))

#define AFTER(a, b) x a##b
#define PAIR(a, b) a##b
#define TRIPLE(a, b, c) a##b##c
#define WORD foo##bar
#define WIDE(x) L##x
#define WIDE_TEXT(x) L## #x
#define FIRST(a, ...) a##__VA_ARGS__
#define LAST(a, ...) __VA_ARGS__##a
#define CALL(name, ...) h(name, ##__VA_ARGS__)
#define CALL_ALL(...) h(0, ##__VA_ARGS__)
#define FIVE 5

/* The two examples of the C standard. */
#define hash_hash # ## #
#define mkstr(a) #a
#define in_between(a) mkstr(a)
#define join(c, d) in_between(c hash_hash d)
#define t(x, y, z) x##y##z

/* These name each other. */
#define f(a) g(a)
#define g(a) f(a)
#define p(a) a *q
#define q(a) p(a)
#define again again again

#define inline
#define const /**/
#define long int
#undef long

static inline const int number = 3;

static inline int plain(const int x) {
  return x + number;
}

#ifndef inline
#error "inline is a macro"
#endif
#undef inline
#if defined(inline) || static || while
#error "words of C have no value here"
#endif

/* These keep a macro, or that there was none. */
#define kept 1
#pragma push_macro("kept")
#undef kept
#pragma push_macro("kept")
#define kept(x) 2

enum { inner = kept() };

#pragma pop_macro("kept")
#ifdef kept
#error "kept was no macro here"
#endif
#pragma pop_macro("kept")
#pragma pop_macro("kept")
#pragma push_macro("never")
#define never 1

_Pragma("pop_macro(\"never\")")
#ifdef never
#error "never was no macro"
#endif

    int main(void) {
  SHOW(AFTER(, y) PAIR(, y) PAIR(x, ) PAIR(, ) + 1);
  SHOW(PAIR(+, +) PAIR(-, >) PAIR(<<, =) PAIR(|, |) PAIR(., 5) PAIR(5, .) PAIR(1, e5));
  SHOW(TRIPLE(x, , z) TRIPLE(, , z) TRIPLE(x, y, ) TRIPLE(1, 2, 3) TRIPLE(1, _, a));
  SHOW(WORD FIRST(x, y, z) FIRST(x) LAST(x, y, z) LAST(x));
  SHOW(CALL(1) CALL(1, ) CALL(1, FIVE, FIVE) CALL_ALL() CALL_ALL(FIVE) CALL_ALL(1, 2));
  SHOW(f(1) g(1) p(2)(9) q(3)(4)(5)again);
  puts(join(x, y));
  int array[] = {t(1, 2, 3), t(, 4, 5), t(6, , 7), t(8, 9, ),
                 t(10, , ),  t(, 11, ), t(, , 12), t(, , )};
  printf("%zu %d %d\n", sizeof array / sizeof *array, array[2], array[6]);
  const wchar_t *wide = WIDE("ab") WIDE_TEXT(c "d\n");
  printf("%ls %d %d\n", wide, WIDE('b') == L'b', (int)wcslen(wide));
  printf("%" PRId64 " %llu\n", INT64_C(7), PAIR(18446744073709551615, ULL));
  int x = 1;
  x PAIR(+, =) 4;
  x PAIR(<<, =) 2;
  x PAIR(+, +);
  printf("%d %d %.0f\n", x, plain(x), PAIR(2., 5e1));
  printf("%d %d\n", kept, inner);
  return 0;
}
