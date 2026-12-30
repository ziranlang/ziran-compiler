/* Writes test programs as C or as an object file, for tests/test_machine_c.py.
 *
 *   machine_test operations | random SEED SIZE  [inline LEVEL] [objects] [loops]
 *                                                [part N] [text]
 *   machine_test operations | random SEED SIZE  [part N] [fixed] code | gpu LEVEL
 *
 * "fixed" is for a program that the linker gives a fixed address (-no-pie).
 * Part 0 has every second function and the data, part 1 the other functions. Linked
 * together they are the program, whoever compiled each. */
#include "../gpu/device.h"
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

static void write_code(MachineUnit *u, const MachineOptions *options) {
  ziran_elf_object object;
  unsigned char *data;
  size_t size;
  char error[256];
  machine_compile(&u, 1, options, &object);
  if (!ziran_elf_write(&object, &data, &size, error, sizeof error)) {
    zx_error("%s", error);
  }
  fwrite(data, 1, size, stdout);
  free(data);
  machine_free_object(&object);
}

/* The same on a GPU. */
static void write_code_there(MachineUnit *u, int level) {
#ifdef ZIRAN_GPU
  char reason[GPU_REASON];
  GpuDevice *gpu = gpu_open(NULL, reason);
  if (!gpu) {
    zx_error("%s", reason);
  }
  MachineGpu *shaders = machine_gpu(gpu);
  write_code(u, &(MachineOptions){.level = level, .threads = 1, .gpu = shaders});
  machine_gpu_free(shaders);
  gpu_close(gpu);
#else
  (void)u, (void)level;
  zx_error("machine_test can use a GPU on Linux only");
#endif
}

static void move_out_of_loops(MachineUnit *u) {
  MachineMemory memory = {0};
  for (size_t k = 0; k < u->function_count; k++) {
    machine_reset(&memory);
    machine_loops(&memory, u, u->functions[k]);
  }
  machine_release(&memory);
}

/* Leaves out what is in the other part. All names are global then. */
static void take_part(MachineUnit *u, size_t part) {
  static char names[4096][16];
  size_t kept = 0;
  MachineUnit *others = calloc(1, sizeof *others);
  others->functions = calloc(u->function_count, sizeof *others->functions);
  for (size_t k = 0; k < u->symbol_count && k < sizeof names / sizeof *names; k++) {
    MachineSymbol *s = u->symbols + k;
    if (!s->name) {
      snprintf(names[k], sizeof names[k], "data%u", (unsigned)k);
      s->name = names[k];
    }
    s->binding = MB_GLOBAL;
    if (s->place != MD_CODE && part) {
      s->place = MD_UNDEFINED;
      s->address_count = 0;
    }
  }
  for (size_t k = 0; k < u->function_count; k++) {
    MachineFunction *f = u->functions[k];
    MachineSymbol *s = u->symbols + f->symbol;
    if (k % 2 == part) {
      s->function = (uint32_t)kept;
      u->functions[kept++] = f;
    } else {
      s->place = MD_UNDEFINED;
      others->functions[others->function_count++] = f;
    }
  }
  u->function_count = kept;
  machine_free(others);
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
             "[objects] [loops] [part N] [text] | code LEVEL | gpu LEVEL");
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
    } else if (!strcmp(argv[i], "part") && i + 1 < argc) {
      take_part(u, (size_t)atoi(argv[i + 1]));
    }
  }
  const char *wrong = machine_check(u);
  if (wrong) {
    zx_error("%s", wrong);
  }
  if (!strcmp(argv[argc - 2], "code")) {
    write_code(u, &(MachineOptions){.level = atoi(argv[argc - 1]),
                                    .threads = 1,
                                    .fixed = !strcmp(argv[argc - 3], "fixed")});
  } else if (!strcmp(argv[argc - 2], "gpu")) {
    write_code_there(u, atoi(argv[argc - 1]));
  } else if (!strcmp(argv[argc - 1], "text")) {
    machine_print(u, stdout);
  } else {
    machine_write_c(u, stdout);
  }
  machine_free(u);
  return ferror(stdout) || fclose(stdout) ? 1 : 0;
}
