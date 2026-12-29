#define _POSIX_C_SOURCE 200809L
#include <locale.h>
#include <stdio.h>
#include <wctype.h>

static void classify(locale_t loc, wint_t c) {
  unsigned flags = 0;
  flags |= !!iswalnum_l(c, loc) << 0;
  flags |= !!iswalpha_l(c, loc) << 1;
  flags |= !!iswblank_l(c, loc) << 2;
  flags |= !!iswcntrl_l(c, loc) << 3;
  flags |= !!iswdigit_l(c, loc) << 4;
  flags |= !!iswgraph_l(c, loc) << 5;
  flags |= !!iswlower_l(c, loc) << 6;
  flags |= !!iswprint_l(c, loc) << 7;
  flags |= !!iswpunct_l(c, loc) << 8;
  flags |= !!iswspace_l(c, loc) << 9;
  flags |= !!iswupper_l(c, loc) << 10;
  flags |= !!iswxdigit_l(c, loc) << 11;
  printf("%u %u %u %u %d %u\n", c, flags, towupper_l(c, loc), towlower_l(c, loc),
         !!iswctype_l(c, wctype_l("alpha", loc), loc),
         towctrans_l(c, wctrans_l("toupper", loc), loc));
}

int main(void) {
  locale_t ascii = newlocale(LC_CTYPE_MASK, "POSIX", NULL);
  locale_t utf = newlocale(LC_CTYPE_MASK, "C.UTF-8", NULL);
  if (!ascii || !utf || newlocale(LC_CTYPE_MASK, "unsupported_locale", NULL)) {
    return 1;
  }
  wint_t points[] = {0,      9,      32,      'A',     'f',      '7',    '!',
                     127,    0x85,   0xa0,    0xb2,    0xdf,     0xe9,   0x130,
                     0x1c5,  0x1f88, 0x301,   0x3a9,   0x661,    0x2003, 0x2028,
                     0x4e00, 0xd800, 0x10428, 0x1f600, 0x110000, WEOF};
  for (size_t i = 0; i < sizeof points / sizeof *points; i++) {
    classify(ascii, points[i]);
    classify(utf, points[i]);
  }
  utf = newlocale(LC_NUMERIC_MASK, "C", utf);
  if (!utf || !iswalnum_l(0xe9, utf) || wctype_l("unknown", utf)) {
    return 2;
  }
  freelocale(utf);
  freelocale(ascii);
  return 0;
}
