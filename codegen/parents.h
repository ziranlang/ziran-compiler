/* ZX01's Parents table as the compiler builds it: for each kind of values that the
 * image names, the function that makes its parent, the kind of that parent's own
 * parent (0 for none) and the text keys that the parent has. The entries live in
 * the program's own table until the image is written. Classes take kinds from 128. */
#ifndef ZIRAN_COMPILER_PARENTS_H
#define ZIRAN_COMPILER_PARENTS_H

#include "../../zx/runtime.h"

enum { PARENTS_FIRST_CLASS = 128 };

/* A kind for a class that no entry has yet. */
uint32_t parents_new_kind(ZxProgram *);
/* Adds an entry. NAMES are text numbers of the program, in any order. */
void parents_add(ZxProgram *, uint32_t kind, uint32_t initializer, uint32_t base,
                 const uint32_t *names, uint32_t count);
/* Drops the entries of plain values, which came with imported images. The program names
 * those that its whole code needs. */
void parents_forget_values(ZxProgram *);
/* Whether FUNCTION makes a parent, which keeps it in the image. */
int parents_initializer(const ZxProgram *, uint32_t function);
/* Marks the texts the entries name in USED, by text number. */
void parents_texts(const ZxProgram *, uint32_t *used);
/* New function and text numbers; UINT32_MAX for a function that is gone, whose
 * entry goes too. */
void parents_relocate(ZxProgram *, const uint32_t *functions, uint32_t function_count,
                      const uint32_t *texts);
/* Gives kinds NEW instead of OLD where FN makes instances or asks for parents. */
void parents_rewrite(ZxFunction *fn, const uint32_t *old, const uint32_t *new,
                     uint32_t count);
void parents_free(ZxProgram *);

#endif
