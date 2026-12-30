#ifndef ZIRAN_C99_MACHINE_H
#define ZIRAN_C99_MACHINE_H

#include "../../machine/unit.h"

/* C for Linux on x86-64: reads one C file with the C frontend and writes it as a
 * MachineUnit, for programs that run on the processor without a ZX runtime below. */

typedef struct {
  const char *path;
  /* Ziran's own folder, which holds src/compiler/frontends/c99/linux. */
  const char *root;
  /* In their order and ended by NULL: "-I" FOLDER, "-D" NAME or NAME=VALUE, "-U" NAME,
   * "-include" FILE, "-fno-strict-aliasing" and an empty text. The system's folders
   * follow by themselves. */
  const char *const *options;
} CMachineFile;

/* The unit of a C file. Files share nothing that changes, so each thread can read one.
 * An error is printed as file:line: text and ends the program. */
MachineUnit *c99_machine_unit(const CMachineFile *);
/* Frees a unit of c99_machine_unit with its names and data. */
void c99_machine_free(MachineUnit *);
/* Writes _Static_assert lines about every type, struct and constant of a C file to OUT,
 * a FILE *. Another compiler that reads the same C file before them checks Ziran's
 * sizes and offsets. */
void c99_machine_layouts(const CMachineFile *, void *out);

#endif
