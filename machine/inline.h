#ifndef ZIRAN_MACHINE_INLINE_H
#define ZIRAN_MACHINE_INLINE_H
#include "unit.h"

/* Builds functions into their callers and then removes the static functions and data
 * that nothing refers to. Level 0 only does this for always_inline, and a level above 3
 * for all that can be built in, as a test. It looks at nothing but UNIT, so each thread
 * can take one.
 *
 * Functions keep their order. Symbols and functions get new numbers, because those of
 * the removed ones go away. */
void machine_inline(MachineUnit *unit, int level);

/* Resolve local function addresses exposed by machine_objects. */
void machine_callbacks(MachineUnit *unit);
#endif
