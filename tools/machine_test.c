/* Writes test programs as C or as an object file, for tools/test_machine_c.py.
 *
 *   machine_test operations | random SEED SIZE  [inline LEVEL] [objects] [loops]
 *                                                [text]
 *   machine_test operations | random SEED SIZE  code LEVEL */
#include "../machine/inline.h"
#include "../machine/machine.h"
#include "../machine/objects.h"
#include "../machine/plan.h"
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

static void write_code(MachineUnit *u, int level) {
  ziran_elf_object object;
  unsigned char *data;
  size_t size;
  char error[256];
  machine_compile(&u, 1, &(MachineOptions){.level = level, .threads = 1}, &object);
  if (!ziran_elf_write(&object, &data, &size, error, sizeof error)) {
    zx_error("%s", error);
  }
  fwrite(data, 1, size, stdout);
  free(data);
  machine_free_object(&object);
}

static void move_out_of_loops(MachineUnit *u) {
  MachineMemory memory = {0};
  for (size_t k = 0; k < u->function_count; k++) {
    machine_reset(&memory);
    machine_loops(&memory, u, u->functions[k]);
  }
  machine_release(&memory);
}

int main(int argc, char **argv) {
  MachineUnit *u = NULL;
  if (argc >= 2 && !strcmp(argv[1], "operations")) {
    u = machine_operations();
  } else if (argc >= 4 && !strcmp(argv[1], "random")) {
    u = machine_random(strtoull(argv[2], NULL, 10),
                       (unsigned)strtoul(argv[3], NULL, 10));
  } else {
    zx_error("usage: machine_test operations | random SEED SIZE  [inline LEVEL] "
             "[objects] [loops] [text] | code LEVEL");
  }
  for (int i = 2; i + 1 < argc; i++) {
    if (!strcmp(argv[i], "inline")) {
      machine_inline(u, atoi(argv[i + 1]));
    }
  }
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "objects")) {
      machine_objects(u);
    } else if (!strcmp(argv[i], "loops")) {
      move_out_of_loops(u);
    }
  }
  const char *wrong = machine_check(u);
  if (wrong) {
    zx_error("%s", wrong);
  }
  if (!strcmp(argv[argc - 2], "code")) {
    write_code(u, atoi(argv[argc - 1]));
  } else if (!strcmp(argv[argc - 1], "text")) {
    machine_print(u, stdout);
  } else {
    machine_write_c(u, stdout);
  }
  machine_free(u);
  return ferror(stdout) || fclose(stdout) ? 1 : 0;
}
