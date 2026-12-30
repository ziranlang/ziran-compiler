/* Writes test programs as C, for tools/test_machine_c.py.
 *
 *   machine_test operations | random SEED SIZE  [inline LEVEL] [text] */
#include "../machine/inline.h"
#include "machine_c.h"
#include "machine_random.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *format, ...) {
  va_list list;
  va_start(list, format);
  vfprintf(stderr, format, list);
  va_end(list);
  fputc('\n', stderr);
  exit(1);
}

int main(int argc, char **argv) {
  MachineUnit *u = NULL;
  if (argc >= 2 && !strcmp(argv[1], "operations")) {
    u = machine_operations();
  } else if (argc >= 4 && !strcmp(argv[1], "random")) {
    u = machine_random(strtoull(argv[2], NULL, 10),
                       (unsigned)strtoul(argv[3], NULL, 10));
  } else {
    zx_error(
        "usage: machine_test operations | random SEED SIZE  [inline LEVEL] [text]");
  }
  for (int i = 2; i + 1 < argc; i++) {
    if (!strcmp(argv[i], "inline")) {
      machine_inline(u, atoi(argv[i + 1]));
    }
  }
  const char *wrong = machine_check(u);
  if (wrong) {
    zx_error("%s", wrong);
  }
  if (!strcmp(argv[argc - 1], "text")) {
    machine_print(u, stdout);
  } else {
    machine_write_c(u, stdout);
  }
  machine_free(u);
  return ferror(stdout) || fclose(stdout) ? 1 : 0;
}
