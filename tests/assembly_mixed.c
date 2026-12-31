#include "zx/memory.h"
#include "assembly_mixed.h"

extern WideEntry WIDE;
extern SingleEntry SINGLE;
/* Test-only access to the hidden entries, without changing their visibility. */
__attribute__((visibility("default")))
const struct Mixed mixed = {WIDE, SINGLE, WIDE_ID, SINGLE_ID, INDIRECT_ID, NARROW_ID};
