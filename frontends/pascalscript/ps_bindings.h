#ifndef ZIRAN_PS_BINDINGS_H
#define ZIRAN_PS_BINDINGS_H
#include "../../core/source.h"

/* Optional <source>.bindings file, one declaration per line:
 * type TSample = record X,Y:Integer; end;
 * type TSamples = array of TSample;
 * type TOptions = set of Byte;
 * type TArgs = array of const;
 * import Sensor.Read(Integer):Real = ./sensor.ts#read
 * export OnSample(Real,var Boolean)
 * ZIRAN_PS_BINDINGS selects a required descriptor instead. Relative module
 * paths resolve from the script, including with a shared descriptor.
 * Names and type names fold to lowercase. Module specifiers and public symbols
 * preserve case. A var parameter crosses the boundary as a writable {v:T}.
 * Declare types in dependency order. Records expose lowercase fields, arrays
 * expose zero-based values and byte sets expose 256 boolean membership flags.
 * Array of const literals use {tag:string,v:any} entries (i/f/b/s for
 * integer, real, boolean and string).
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
      *result;        /* NULL module: event; NULL result: procedure */
  Source *definition; /* Pascal type expression for a type declaration. */
  PsParam *params;
  PsBinding *next;
};

PsBinding *ps_bindings_load(Source *source);
#endif
