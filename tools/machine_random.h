#ifndef ZIRAN_MACHINE_RANDOM_H
#define ZIRAN_MACHINE_RANDOM_H
#include "../machine/unit.h"

/* A whole program as one unit, with a main that prints checksums. The same seed and
 * size give the same program. All its behaviour is defined, so every way to compile it
 * must print the same: no address, no NaN's bits and no undefined operation reaches the
 * output. SIZE is about the number of statements in a function. */
MachineUnit *machine_random(uint64_t seed, unsigned size);

/* A program that does every integer, float, conversion and memory operation on values
 * it loads, compares with results that this tool calculated, prints each difference and
 * returns 1 if there is one. */
MachineUnit *machine_operations(void);
#endif
