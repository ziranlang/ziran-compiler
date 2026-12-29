#ifndef ZIRAN_COMPILER_EMIT_H
#define ZIRAN_COMPILER_EMIT_H
#include "compiler.h"
#include <stdlib.h>
#include <string.h>

/* Instructions grow from the front and their operands from the back of a
 * single allocation owned by the function. Patches use instruction indices.
 * Neither an instruction nor an operand pointer survives the next emit. */
typedef struct {
  size_t capacity, used;
  /* The line that the next instructions come from, or 0, and the room for lines. */
  uint32_t line, lines;
} CodeBuffer;

/* The lines are beside the code, and only exist once one is known. */
static inline void grow_lines(CodeBuffer *buffer, ZxFunction *fn, uint32_t index) {
  size_t count = buffer->lines ? buffer->lines : 32;
  while (count <= index) {
    if (count > UINT32_MAX / 2) {
      zx_error("function size overflow");
    }
    count *= 2;
  }
  if (count > SIZE_MAX / sizeof *fn->code_lines) {
    zx_error("function size overflow");
  }
  uint32_t *lines = realloc(fn->code_lines, count * sizeof *lines);
  if (!lines) {
    zx_error("out of memory");
  }
  /* Only instructions preceding the first known line need zeroes. */
  if (!buffer->lines && index) {
    memset(lines, 0, index * sizeof *lines);
  }
  fn->code_lines = lines;
  buffer->lines = (uint32_t)count;
}

static inline uint32_t append_instruction(CodeBuffer *buffer, ZxFunction *fn,
                                          uint32_t op, const uint32_t *args,
                                          size_t count, int result, uint32_t reg) {
  if (count > UINT32_MAX - result || fn->length == UINT32_MAX ||
      count + result > (SIZE_MAX - buffer->used) / sizeof *args) {
    zx_error("function size overflow");
  }
  size_t size = (count + result) * sizeof *args, used = buffer->used + size;
  size_t n = (size_t)fn->length + 1;
  if (n > (SIZE_MAX - used) / sizeof *fn->code) {
    zx_error("function size overflow");
  }
  size_t need = n * sizeof *fn->code + used;
  if (need > buffer->capacity) {
    size_t capacity = buffer->capacity ? buffer->capacity : 128;
    while (capacity < need) {
      capacity = capacity <= SIZE_MAX / 2 ? capacity * 2 : need;
    }
    unsigned char *bytes = realloc(fn->code, capacity);
    if (!bytes) {
      zx_error("out of memory");
    }
    fn->code = (ZxInstruction *)bytes;
    fn->packed_operands = 1;
    if (buffer->used) {
      memmove(bytes + capacity - buffer->used, bytes + buffer->capacity - buffer->used,
              buffer->used);
    }
    uint32_t *end = (uint32_t *)(bytes + capacity);
    for (uint32_t i = 0; i < fn->length; i++) {
      end -= fn->code[i].count;
      fn->code[i].args = end;
    }
    buffer->capacity = capacity;
  }
  buffer->used = used;
  uint32_t *out = (uint32_t *)((unsigned char *)fn->code + buffer->capacity - used);
  if (result) {
    out[0] = reg;
  }
  if (count) {
    memcpy(out + result, args, count * sizeof *args);
  }
  uint32_t index = fn->length++;
  ZxInstruction *inst = &fn->code[index];
  inst->op = op;
  inst->count = (uint32_t)count + result;
  inst->args = out;
  if (buffer->line || fn->code_lines) {
    if (index >= buffer->lines) {
      grow_lines(buffer, fn, index);
    }
    fn->code_lines[index] = buffer->line;
  }
  return index;
}

/* The words of a NUMBER. Processors give their own NaN different bits, and no program
 * can tell them apart, so every image has the same ones. */
static inline void number_words(double value, uint32_t words[2]) {
  uint64_t bits = UINT64_C(0x7ff8000000000000);
  if (value == value) {
    memcpy(&bits, &value, sizeof bits);
  }
  words[0] = (uint32_t)bits;
  words[1] = (uint32_t)(bits >> 32);
}

#endif
