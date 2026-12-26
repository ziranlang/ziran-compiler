#include <stdio.h>

#define FRAGMENT "ab\0cd"
#define STR2 FRAGMENT FRAGMENT
#define STR4 STR2 STR2
#define STR8 STR4 STR4
#define STR16 STR8 STR8
#define STR32 STR16 STR16
#define STR64 STR32 STR32
#define STR128 STR64 STR64
#define STR256 STR128 STR128
#define STR512 STR256 STR256
#define STR1024 STR512 STR512
#define STR2048 STR1024 STR1024
#define STR4096 STR2048 STR2048

static const char many[] = STR4096;

int main(void) {
  const char *embedded = "a\0"
                         "b"
                         "\0c";
  const char *empty = ""
                      ""
                      "";
  const int *wide = L"A"
                    L"\u03a9"
                    L"\U0001f600";
  const int *mixed = L"A"
                     ""
                     "B";
  const int *unicode = L"\u03a9"
                       "\u03bb";
  const int *wide_zero = L"A\0"
                         "B";
  int sum = 0;
  for (size_t i = 0; i < sizeof many; i++) {
    sum += (unsigned char)many[i];
  }
  printf("long %zu %d %d %d %d %d\n", sizeof many, many[0], many[2],
         many[sizeof many - 2], many[sizeof many - 1], sum);
  printf("null %zu %d %d %d %d %d %d\n",
         sizeof("a\0"
                "b"
                "\0c"),
         embedded[0], embedded[1], embedded[2], embedded[3], embedded[4], embedded[5]);
  printf("empty %zu %d\n",
         sizeof(""
                ""
                ""),
         empty[0]);
  printf("wide %zu %d %d %d %d\n",
         sizeof(L"A"
                L"\u03a9"
                L"\U0001f600"),
         wide[0], wide[1], wide[2], wide[3]);
  printf("mixed %zu %d %d %d\n",
         sizeof(L"A"
                ""
                "B"),
         mixed[0], mixed[1], mixed[2]);
  printf("unicode %zu %d %d %d\n",
         sizeof(L"\u03a9"
                "\u03bb"),
         unicode[0], unicode[1], unicode[2]);
  printf("wide-null %zu %d %d %d %d\n",
         sizeof(L"A\0"
                "B"),
         wide_zero[0], wide_zero[1], wide_zero[2], wide_zero[3]);
  return 0;
}
