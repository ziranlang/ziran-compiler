#ifndef ZIRAN_COMPILER_CODEGEN_REGEXP_H
#define ZIRAN_COMPILER_CODEGEN_REGEXP_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  size_t start, length;
  uint32_t group;
} RegExpName;

/* A literal in the form of the engine's patterns, as literalRegExp of
 * ziran/javascript/regexp takes it. The arrays belong to the caller. */
typedef struct {
  char error[128]; /* Empty when the literal is valid. */
  uint16_t *pattern, *names;
  size_t length, name_count, group_count, parent_count, engine_groups;
  double shape;
  int options;   /* Of PATTERN_COMPILE. */
  int uncertain; /* Whether some texts can match otherwise than in ECMAScript. */
  RegExpName *name;
  uint32_t *groups, *parents; /* From 1, or no count when they say nothing. */
} RegExpLiteral;

/* SOURCE and FLAGS are UTF-16. */
void regexp_translate(const uint16_t *source, size_t length, const uint16_t *flags,
                      size_t flag_count, RegExpLiteral *out);
void regexp_free(RegExpLiteral *);
/* Whether a pattern of this SHAPE must search from the start of a text. */
int regexp_from_start(double shape);
/* The number of capture groups in a pattern of this SHAPE. */
int regexp_groups(double shape);

#endif
