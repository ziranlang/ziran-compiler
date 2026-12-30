#ifndef ZIRAN_MACHINE_H
#define ZIRAN_MACHINE_H
#include "../../../modules/elf/ziran_elf.h"
#include "unit.h"

/* Machine code for x86-64 Linux from the C files of a program. */

typedef struct {
  int level;        /* 0 to 3: how much to optimize */
  unsigned threads; /* at least 1 */
  int gpu;          /* The rules run on the GPU. */
} MachineOptions;

/* Compiles all UNITS of a program and gives the object file of each one. The objects do
 * not depend on the number of threads or on the GPU. A unit reaches what another one of
 * them defines without a table of addresses, so the objects have to be linked together.
 * The units change. The objects use their names, so they have to stay. */
void machine_compile(MachineUnit **units, size_t count, const MachineOptions *,
                     ziran_elf_object *objects);
void machine_free_object(ziran_elf_object *);

#endif
