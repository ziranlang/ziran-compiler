/* Per-language views projected from the image's descriptor table.
 *
 * The descriptors are the one public type source: an import binds from
 * them, and these emitters render the same table for editors and readers.
 * TypeScript gets declarations, C a header, Lua annotation comments and
 * Python a stub. The frontend also projects declaration syntax from these
 * records when a signature requires lexical type-variable binding. */
#ifndef ZIRAN_TYPE_VIEWS_H
#define ZIRAN_TYPE_VIEWS_H

#include <stdio.h>

#include "../../../zx/runtime.h"

void type_views_ts(ZxRuntime *, FILE *out);
void type_views_ts_type(ZxRuntime *, uint32_t descriptor, FILE *out);

/* The most work a view may take: the bytes it reads from the image plus eight for
   each type, so its text ends earlier, at about 10 MiB. The largest package has
   140,000 bytes of text. */
enum { TYPE_VIEWS_TEXT = 16 * 1024 * 1024 };

/* The text of one generic signature or declaration. NAMES holds the result of
   type_views_names and LEFT what may still be printed, in bytes. */
void type_views_ts_signature(ZxRuntime *, uint32_t generic, const uint32_t *names,
                             size_t *left, FILE *out);
void type_views_ts_template(ZxRuntime *, uint32_t template, const uint32_t *names,
                            size_t *left, FILE *out);

/* For each string the named record it belongs to, as offset + 1. The COUNT records
   in OWN take their names before records of other modules. Freed by the caller. */
uint32_t *type_views_names(ZxProgram *, const uint32_t *own, uint32_t count);

/* What NAME means without a declaration: a type of the language itself, such as
   Map, or one of the "ziran" module, such as Element. Otherwise 0. */
enum { TYPE_VIEWS_LANGUAGE = 1, TYPE_VIEWS_HOST = 2 };

int type_views_builtin(const char *name);

/* What a member's name in brackets is: an index signature such as [key: string],
   or a well-known symbol such as [Symbol.iterator]. Otherwise 0. */
enum { TYPE_VIEWS_INDEX = 1, TYPE_VIEWS_SYMBOL = 2 };

int type_views_bracket(const char *name);

/* The type at tuple position AT. KINDS gets a bit for each kind of note on it that
   says how the position is filled, LABEL the text of its name, if it has one. */
uint32_t type_views_position(const ZxProgram *, uint32_t at, unsigned *kinds,
                             uint32_t *label);

/* Those of the COUNT named TYPES that no exported value leads to, directly or
   through another one. Freed by the caller. */
uint32_t *type_views_unreached(ZxRuntime *, const uint32_t *types, uint32_t *count);

/* The TypeScript view with extra descriptor roots: a C module's declared
   public types print even when no export references them. */
void type_views_ts_roots(ZxRuntime *, FILE *out, const uint32_t *roots,
                         uint32_t root_count);

void type_views_header(ZxRuntime *, FILE *out);
void type_views_lua(ZxRuntime *, FILE *out);
void type_views_python(ZxRuntime *, FILE *out);

#endif
