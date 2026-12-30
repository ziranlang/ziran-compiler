#ifndef ZIRAN_MACHINE_OBJECTS_H
#define ZIRAN_MACHINE_OBJECTS_H
#include "unit.h"

/* Turns small structs and variables on the stack into registers, one for each piece
 * that the function reads or writes by itself. An object qualifies if every use of its
 * address is a load, store, move or fill at a fixed place, or passes it to a call as a
 * struct. For such a call the pieces go through a temporary object.
 *
 * Structs that go by value from function to function, such as ZxValue, then cost
 * nothing once machine_inline has built these functions into one. */
void machine_objects(MachineUnit *unit);
#endif
