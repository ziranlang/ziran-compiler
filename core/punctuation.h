#ifndef ZIRAN_COMPILER_PUNCTUATION_H
#define ZIRAN_COMPILER_PUNCTUATION_H

#include "source.h"

/* Tokens retain a NUL-terminated spelling, even when their input goes away. */
static inline const char *source_punctuation(Arena *arena, const char *at,
                                             size_t length) {
  static const char singles[128][2] = {
      ['!'] = "!", ['#'] = "#", ['$'] = "$", ['%'] = "%", ['&'] = "&", ['('] = "(",
      [')'] = ")", ['*'] = "*", ['+'] = "+", [','] = ",", ['-'] = "-", ['.'] = ".",
      ['/'] = "/", [':'] = ":", [';'] = ";", ['<'] = "<", ['='] = "=", ['>'] = ">",
      ['?'] = "?", ['@'] = "@", ['['] = "[", [']'] = "]", ['^'] = "^", ['`'] = "`",
      ['{'] = "{", ['|'] = "|", ['}'] = "}", ['~'] = "~"};
  unsigned char ch = (unsigned char)*at;
  if (length == 1 && ch < 128 && singles[ch][0]) {
    return singles[ch];
  }
  return source_text(arena, at, length);
}

#endif
