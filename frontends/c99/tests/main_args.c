#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char **saved;
static void after_main(void) {
  printf("exit %s\n", saved[1]);
}

int main(int argc, char *argv[]) {
  if (argc < 1 || !argv[0] || !*argv[0] || argv[argc]) return 2;
  if (argc == 1) {
    puts("program name and sentinel");
    return 0;
  }
  if (argc != 6 || strcmp(argv[1], "abc") || *argv[2] || strcmp(argv[3], "two words") ||
      strcmp(argv[4], "λ😀") || strcmp(argv[5], "--flag")) return 3;
  saved = argv;
  if (atexit(after_main)) return 4;
  argv[1][0] = 'A';
  argv[2] = argv[3];
  printf("%s %s %s\n", argv[1], argv[2], argv[4]);
  return 7;
}

/* The implicit entry must not depend on macros active at the end of the file. */
#define main no_such_entry
#define words 1
