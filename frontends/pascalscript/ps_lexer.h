#ifndef ZIRAN_PS_LEXER_H
#define ZIRAN_PS_LEXER_H
#include "../../core/source.h"

/* Active callback directives retain their argument and include location. */
enum { PS_EVENT = 512, PS_COMMAND };

/* Offsets are half-open byte ranges in the originating file. Names are
 * lowercase. Strings are decoded UTF-8 and may contain embedded zeroes.
 * Numbers retain their raw spelling. All punctuation uses TOK_OPERATOR. */
typedef struct {
  int kind;
  Source *source;
  size_t start, end, text_length;
  const char *text;
  double number;
} PsToken;

/* Arena-owned. The count excludes the final TOK_END sentinel.
 * By default includes are relative to the including source. With ZIRAN_PS_INCLUDE
 * set, all levels search the entry directory first, then the specified shared
 * directory (absolute or relative to the entry directory). */
PsToken *ps_lex(Source *source, size_t *count);
#endif
