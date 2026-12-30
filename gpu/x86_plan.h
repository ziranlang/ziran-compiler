#ifndef ZIRAN_GPU_X86_PLAN_H
#define ZIRAN_GPU_X86_PLAN_H
#include "x86.h"

#ifdef ZIRAN_GPU
/* What the two halves of the plan share: x86.c for functions of numbers, and
 * x86_dynamic.c for functions with dynamic values. */

/* Makes room for COUNT words and returns their place, which stays valid until the next
 * call. */
uint32_t *x86_add(X86Words *, size_t count);
/* Adds an item and returns its words. */
uint32_t *x86_add_item(X86Plan *, uint32_t kind, uint32_t type, uint32_t result,
                       uint32_t to, uint32_t x, uint32_t y, uint32_t z);
/* The number of the next item. */
uint32_t x86_next(const X86Plan *);
/* Adds 64 bits to the data that code reads and returns their offset. */
uint32_t x86_wide_data(X86Plan *, uint64_t);
/* The line in the source of operation PC, or 0. */
uint32_t x86_line_of(const ZxFunction *, uint32_t pc);
/* Adds the items of a function with dynamic values. */
void x86_dynamic_function(X86Plan *, uint32_t id);
#endif
#endif
