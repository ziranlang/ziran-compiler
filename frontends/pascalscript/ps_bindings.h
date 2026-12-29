#ifndef ZIRAN_PS_BINDINGS_H
#define ZIRAN_PS_BINDINGS_H
#include "../../core/source.h"

/* Optional <source>.bindings file, one declaration per line:
 * import Sensor.Read(Integer):Real = ./sensor.ts#read
 * export OnSample(Real,var Boolean)
 * ZIRAN_PS_BINDINGS selects a required descriptor instead. Relative module
 * paths resolve from the script, including with a shared descriptor.
 * Names and type names fold to lowercase. Module specifiers and public symbols
 * preserve case. A var parameter crosses the boundary as a writable {v:T}.
 * All storage belongs to the source arena. */
typedef struct PsParam PsParam;

struct PsParam {
  const char *type;
  int reference;
  PsParam *next;
};

typedef struct PsBinding PsBinding;

struct PsBinding {
  const char *name, *module, *symbol,
      *result; /* NULL module: event; NULL result: procedure */
  PsParam *params;
  PsBinding *next;
};

PsBinding *ps_bindings_load(Source *source);
#endif
