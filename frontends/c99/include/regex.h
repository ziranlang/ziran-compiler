#ifndef ZIRAN_C_REGEX_H
#define ZIRAN_C_REGEX_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wctype.h>
#include "../../../../../modules/text/regex.h"

typedef ptrdiff_t regoff_t;

typedef struct {
  int re_magic;
  size_t re_nsub;
  const char *re_endp;
  ZxRegex *re_g;
  int __flags;
} regex_t;

typedef struct {
  regoff_t rm_so, rm_eo;
} regmatch_t;

#define REG_BASIC 0
#define REG_EXTENDED 1
#define REG_ICASE 2
#define REG_NOSUB 4
#define REG_NEWLINE 8
#define REG_NOSPEC 16
#define REG_PEND 32
#define REG_DUMP 128
#define REG_GNU 256

#define REG_NOMATCH 1
#define REG_BADPAT 2
#define REG_ECOLLATE 3
#define REG_ECTYPE 4
#define REG_EESCAPE 5
#define REG_ESUBREG 6
#define REG_EBRACK 7
#define REG_EPAREN 8
#define REG_EBRACE 9
#define REG_BADBR 10
#define REG_ERANGE 11
#define REG_ESPACE 12
#define REG_BADRPT 13
#define REG_EMPTY 14
#define REG_ASSERT 15
#define REG_INVARG 16
#define REG_ILLSEQ 17
#define REG_ATOI 255
#define REG_ITOA 256

#define REG_NOTBOL 1
#define REG_NOTEOL 2
#define REG_STARTEND 4
#define REG_TRACE 256
#define REG_LARGE 512
#define REG_BACKR 1024

#include <__regex_pattern.h>

static inline int regcomp(regex_t *re, const char *expression, int flags) {
  if ((flags & REG_EXTENDED) && (flags & REG_NOSPEC)) {
    return REG_INVARG;
  }
  if ((flags & REG_PEND) && (!re->re_endp || re->re_endp < expression)) {
    return REG_INVARG;
  }
  size_t len =
      flags & REG_PEND ? (size_t)(re->re_endp - expression) : strlen(expression);
  struct __c_rx_pattern p = {0};
  int error = __c_rx_translate(&p, expression, len, flags);
  if (error) {
    free(p.bytes);
    return error;
  }
  int options = ZX_REGEX_WORD_EDGES |
                (flags & REG_NEWLINE ? ZX_REGEX_MULTILINE : ZX_REGEX_DOTALL);
  if (flags & REG_ICASE) {
    options |= ZX_REGEX_IGNORECASE;
  }
  ZxRegexError why;
  ZxRegex *compiled = zx_regex_compile(p.bytes, p.used, options, &why);
  free(p.bytes);
  if (!compiled) {
    return why == ZX_REGEX_BAD_REPEAT ? REG_BADBR : REG_ESPACE;
  }
  re->re_g = compiled;
  re->re_nsub = compiled->group_count;
  re->__flags = flags;
  re->re_magic = 0xf265;
  return 0;
}

static inline int regexec(const regex_t *re, const char *text, size_t count,
                          regmatch_t *matches, int flags) {
  if (!re->re_magic) {
    return REG_BADPAT;
  }
  size_t start = 0, length;
  if (flags & REG_STARTEND) {
    if (!matches || matches[0].rm_so < 0 || matches[0].rm_eo < matches[0].rm_so) {
      return REG_INVARG;
    }
    start = matches[0].rm_so;
    length = matches[0].rm_eo - start;
  } else {
    length = strlen(text);
  }
  int options = ZX_REGEX_STRICT_END;
  if (count && !(re->__flags & REG_NOSUB)) {
    options |= ZX_REGEX_LONGEST;
    if (count > 1) {
      options |= ZX_REGEX_REPEAT_CAPTURES;
    }
  }
  if (flags & REG_NOTBOL) {
    options |= ZX_REGEX_NOTBOL;
  }
  if (flags & REG_NOTEOL) {
    options |= ZX_REGEX_NOTEOL;
  }
  ZxRegexMatch hit;
  if (!zx_regex_search_options(re->re_g, text + start, length, 0, 0, 0, options,
                               &hit)) {
    return hit.error == ZX_REGEX_OK ? REG_NOMATCH : REG_ESPACE;
  }
  if (!(re->__flags & REG_NOSUB)) {
    for (size_t i = 0; i < count; i++) {
      if (i > re->re_nsub || hit.start[i] < 0) {
        matches[i].rm_so = -1;
        matches[i].rm_eo = -1;
      } else {
        matches[i].rm_so = (regoff_t)start + hit.start[i];
        matches[i].rm_eo = (regoff_t)start + hit.end[i];
      }
    }
  }
  return 0;
}

static inline void regfree(regex_t *re) {
  if (re->re_magic) {
    zx_regex_free(re->re_g);
    re->re_magic = 0;
    re->re_g = NULL;
  }
}

static inline size_t regerror(int code, const regex_t *re, char *out, size_t capacity) {
  static const char *const names[] = {
      "",           "REG_NOMATCH", "REG_BADPAT",  "REG_ECOLLATE",
      "REG_ECTYPE", "REG_EESCAPE", "REG_ESUBREG", "REG_EBRACK",
      "REG_EPAREN", "REG_EBRACE",  "REG_BADBR",   "REG_ERANGE",
      "REG_ESPACE", "REG_BADRPT",  "REG_EMPTY",   "REG_ASSERT",
      "REG_INVARG", "REG_ILLSEQ"};
  static const char *const messages[] = {"*** unknown regexp error code ***",
                                         "regexec() failed to match",
                                         "invalid regular expression",
                                         "invalid collating element",
                                         "invalid character class",
                                         "trailing backslash (\\)",
                                         "invalid backreference number",
                                         "brackets ([ ]) not balanced",
                                         "parentheses not balanced",
                                         "braces not balanced",
                                         "invalid repetition count(s)",
                                         "invalid character range",
                                         "out of memory",
                                         "repetition-operator operand invalid",
                                         "empty (sub)expression",
                                         "\"can't happen\" -- you found a bug",
                                         "invalid argument to regex routine",
                                         "illegal byte sequence"};
  char value[32];
  int number = code & ~REG_ITOA;
  int valid = number > 0 && number <= REG_ILLSEQ;
  const char *text = messages[valid ? number : 0];
  if (code == REG_ATOI) {
    int id = 0;
    if (re && re->re_endp) {
      for (int i = 1; i <= REG_ILLSEQ; i++) {
        if (!strcmp(re->re_endp, names[i])) {
          id = i;
          break;
        }
      }
    }
    snprintf(value, sizeof value, "%d", id);
    text = value;
  } else if (code & REG_ITOA) {
    if (valid) {
      text = names[number];
    } else {
      snprintf(value, sizeof value, "REG_0x%x", (unsigned)number);
      text = value;
    }
  }
  size_t size = strlen(text) + 1;
  if (capacity) {
    size_t n = (size < capacity ? size : capacity) - 1;
    memcpy(out, text, n);
    out[n] = 0;
  }
  return size;
}
#endif
