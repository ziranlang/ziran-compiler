/* Language-neutral public type descriptors for typed exports.
 *
 * The frontend's Type* trees are walked into a flat word table on the ZX
 * program: interned descriptors that the image can carry beside each export
 * regardless of the source language. Scalars reuse the runtime value kinds;
 * BYTES and UNKNOWN are descriptor-space extensions. */
#ifndef ZIRAN_TYPE_RECORDS_H
#define ZIRAN_TYPE_RECORDS_H

#include "../../../zx/image.h"
#include "../../core/source.h"

typedef struct TypeRecorder TypeRecorder;

/* A ZX01 function has at most one optional-parameter word, at any arity. */
static inline int type_parameter_optional(uint32_t mask, size_t index) {
  return index < 32 && (mask & (UINT32_C(1) << index));
}

/* Starts a capture. The program receives the flat descriptor table. */
TypeRecorder *type_records_start(ZxRuntime *runtime);

/* Describes one exported value's type and returns the descriptor index,
 * UINT32_MAX when there is no symbol. Optional parameters must fit the
 * single ZX01 mask word. */
uint32_t type_records_next(ZxProgram *, uint32_t at);

/* Records every type a TypeScript library exports. Returns their offsets, freed
   by the caller. */
uint32_t *type_records_types(TypeRecorder *, Frontend *, SourceModule *,
                             uint32_t *count);

/* Lists the entry's named TYPES that its values do not mention, after the last
   other record. type_records_public finds that list in a program. */
void type_records_publish(TypeRecorder *, const uint32_t *types, uint32_t count);
uint32_t type_records_public(ZxProgram *);

/* Marks each string that the root's exports and its COUNT named TYPES use as the name
 * of a type without a record: 1 when the language has a type of that name, else 2.
 * NULL when every type has one. Freed by the caller. */
unsigned char *type_records_missing(ZxProgram *, uint32_t *types, uint32_t count);

/* Drops every record that the root's exports do not lead to. The COUNT named TYPES
 * are the root's own; with KEEP they stay and TYPES gets their new places. */
void type_records_compact(ZxProgram *, uint32_t *types, uint32_t count, int keep);
uint32_t type_records_export(TypeRecorder *, Frontend *, SourceModule *module, Type *,
                             Node *node);

/* Starts another module. Export names repeat between modules, so the signatures
 * declared for the last one no longer count. */
void type_records_module(TypeRecorder *);

/* Captures a C module's declared public types (the zxv_type_source text)
 * into named entries: interfaces with flattened extends, type aliases,
 * unions with literals and function signatures. Declarations whose base or
 * referenced shape was not captured earlier fail with the exact name. */
void type_records_tree(TypeRecorder *, Frontend *, SourceModule *, Node *tree);
Node *type_records_declarations(Frontend *, ZxRuntime *, const uint32_t *roots,
                                uint32_t count, Source *source);

/* Captures the declared public types a C99 module spells in its own
   declarations: typed prototypes and extern const declarations for the
   exports, typedef struct records, enums naming string literals, unions
   over callback-or-nothing, and value aliases. Annotations (ZX_OPTIONAL,
   ZX_ARRAY, ZX_STRING_INDEX, ZX_NUMBER_INDEX) and the scalar spellings
   attach by source line. Runs after type_records_source, whose exports it
   keeps. */
struct C99;
void type_records_c99(TypeRecorder *, Frontend *, SourceModule *module, struct C99 *c);

/* The declared signature for an export name, UINT32_MAX when the module's
 * declared text does not give one. */
uint32_t type_records_signature(TypeRecorder *, const char *name);

/* Frees the capture map. The descriptor table stays on the program. */
void type_records_finish(TypeRecorder *);

/* Rebuilds the program's list of descriptor word positions that carry
   string indices. The linker calls it before string compaction so names
   from capture and from merged imports alike are kept and rebased. */
void type_records_refresh_string_refs(ZxProgram *);

/* The descriptor offsets of every named type the declared text captured,
   deduplicated, as a malloc'd array the caller frees. The views treat
   these as extra roots so a declared public type prints even when no
   export references it. */
uint32_t *type_records_declared(TypeRecorder *, uint32_t *count);

/* Prints every typed export of the root module from the descriptor table. */
void type_records_dump(ZxRuntime *, FILE *out);

/* Prints one descriptor's text form (identifiers JSON-escaped) for readers
   such as the inspector. BUDGET is what is left to print of the whole image.
   WRITTEN holds a byte per descriptor word, to write each named type out only
   once in all the calls that share it. */
enum { TYPE_RECORDS_BUDGET = 4 * 1024 * 1024 };

void type_records_print(ZxRuntime *, uint32_t descriptor, uint32_t *budget,
                        unsigned char *written, FILE *out);

/* Appends an imported image's whole descriptor table to the host program's,
   remapping every string reference through resolve. Import-time type binding
   reads the imported table; the merged copy keeps the host's own image
   self-contained. */
void type_records_merge(ZxProgram *host, ZxProgram *input,
                        uint32_t (*resolve)(void *, uint32_t), void *ctx);

/* Descriptor reading for import-time type binding. A bind pass reconstructs
   the frontend Type trees of one image's table; named records register
   across the whole table (a name without a record reads as unknown) and
   declare themselves as exported type symbols when a scope is given. */
typedef struct TypeViews TypeViews;

TypeViews *type_records_bind(Frontend *, ZxRuntime *, Scope *type_exports);

/* Returns the reconstructed Type of one descriptor, NULL when the image
   does not describe it. */
Type *type_records_bound(TypeViews *, uint32_t descriptor);

void type_records_unbind(TypeViews *);

#endif
