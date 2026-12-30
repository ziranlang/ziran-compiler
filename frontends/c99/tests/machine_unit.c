/* Reads one C file as `ziran cc` does and writes what the reader made of it: C for
 * another compiler, the unit as text, lines that check sizes and offsets, or the lines
 * with loads and stores and whether these may touch objects of other types. */
#include "../../../core/profile.h"
#include "../../../driver/packages/packages.h"
#include "../../../tools/machine_c.h"
#include "../machine.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* What the rest of the compiler gives the C reader. */
_Noreturn void zx_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  fprintf(stderr, "error: ");
  vfprintf(stderr, format, args);
  fprintf(stderr, "\n");
  va_end(args);
  exit(1);
}

char *package_path(Arena *arena, const char *directory, const char *name) {
  char *path = source_alloc(arena, strlen(directory) + strlen(name) + 2);
  sprintf(path, "%s/%s", directory, name);
  return path;
}

void compiler_profile_count(const char *name, uint64_t count) {
  (void)name;
  (void)count;
}

int compiler_profile_enabled(void) {
  return 0;
}

FILE *frontend_open(Frontend *frontend, const char *path) {
  (void)frontend;
  return fopen(path, "rb");
}

SourceModule *frontend_import(Frontend *frontend, SourceModule *from,
                              const char *name) {
  (void)frontend;
  (void)from;
  zx_error("a C file for Linux imports %s", name);
}

/* Only programs with packages get to these. */
int package_subpath(const char *path) {
  zx_error("a C file for Linux uses the package %s", path);
}

char *package_project_cache(Arena *arena, const char *root) {
  (void)arena;
  zx_error("a C file for Linux uses the packages of %s", root);
}

char *package_resolve(Frontend *frontend, const char *import, PackageImport kind) {
  (void)frontend;
  (void)kind;
  zx_error("a C file for Linux imports %s", import);
}

static void write_aliases(const MachineUnit *unit) {
  for (size_t i = 0; i < unit->function_count; i++) {
    const MachineFunction *f = unit->functions[i];
    for (size_t at = 0; at < f->count; at++) {
      const MachineOp *op = f->code + at;
      if (op->op == MO_LOAD || op->op == MO_STORE) {
        printf("%u %s %d\n", op->line, op->op == MO_LOAD ? "load" : "store",
               op->aliases);
      }
    }
  }
}

int main(int argc, char **argv) {
  if (argc < 4) {
    zx_error("use: machine_unit --c|--text|--layouts|--aliases ROOT FILE.c [OPTION "
             "VALUE]...");
  }
  const CMachineFile file = {
      .root = argv[2], .path = argv[3], .options = (const char *const *)argv + 4};
  if (!strcmp(argv[1], "--layouts")) {
    c99_machine_layouts(&file, stdout);
    return 0;
  }
  MachineUnit *unit = c99_machine_unit(&file);
  const char *wrong = machine_check(unit);
  if (wrong) {
    zx_error("%s: %s", argv[3], wrong);
  }
  if (!strcmp(argv[1], "--text")) {
    machine_print(unit, stdout);
  } else if (!strcmp(argv[1], "--aliases")) {
    write_aliases(unit);
  } else {
    machine_write_c(unit, stdout);
  }
  c99_machine_free(unit);
  return 0;
}
