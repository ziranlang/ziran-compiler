/* The start of a native call context, which generated code reads in place.
 * Include after the fixture's Value. context_reads() in codegen/native/llvm.c
 * checks the same layout against the runtime's own structures. */
#ifndef ZIRAN_NATIVE_FIXTURE_CONTEXT_H
#define ZIRAN_NATIVE_FIXTURE_CONTEXT_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
  void *parent;
  Value closure, *registers, *locals;
  uint32_t nregisters, nlocals, line;
  const uint32_t *debug_scope;
  size_t debug_count;
  void *stack;
  size_t stack_used;
  unsigned native;
  uint32_t root_pc;
} Frame;

typedef struct {
  Frame frame;
  const Value *strings;
  const void *modules;
} NativeContext;

typedef struct {
  void *next;
  uint16_t type;
  int16_t builtin;
  uint32_t function;
  size_t length, capacity;
  void *data;
  Value *items;
} Heap;
#endif
