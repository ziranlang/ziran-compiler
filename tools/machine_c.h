#ifndef ZIRAN_MACHINE_C_H
#define ZIRAN_MACHINE_C_H
#include "../machine/unit.h"
#include <stdio.h>

/* Writes a unit as C for GCC or Clang on x86-64 Linux, to check what reads or makes
 * units: the same program must work the same with Ziran's machine code and with theirs.
 *
 * Compile the C with -fno-strict-aliasing -fwrapv -fno-math-errno -ffp-contract=off -w.
 * The compiler itself does not contain this. */
void machine_write_c(const MachineUnit *unit, FILE *out);
#endif
