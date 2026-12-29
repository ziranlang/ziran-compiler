#ifndef ZIRAN_COMPILER_PUNCTUATION_H
#define ZIRAN_COMPILER_PUNCTUATION_H

#include "source.h"

/* Tokens retain a NUL-terminated spelling, even when their input goes away. */
static const char source_single_punctuation[128][2] = {
    ['!'] = "!", ['#'] = "#", ['$'] = "$", ['%'] = "%", ['&'] = "&", ['('] = "(",
    [')'] = ")", ['*'] = "*", ['+'] = "+", [','] = ",", ['-'] = "-", ['.'] = ".",
    ['/'] = "/", [':'] = ":", [';'] = ";", ['<'] = "<", ['='] = "=", ['>'] = ">",
    ['?'] = "?", ['@'] = "@", ['['] = "[", [']'] = "]", ['^'] = "^", ['`'] = "`",
    ['{'] = "{", ['|'] = "|", ['}'] = "}", ['~'] = "~"};

static inline const char *source_punctuation(Arena *arena, const char *at,
                                             size_t length) {
  unsigned char ch = (unsigned char)*at;
  if (length == 1 && ch < 128 && source_single_punctuation[ch][0]) {
    return source_single_punctuation[ch];
  }
  return source_text(arena, at, length);
}

#endif
