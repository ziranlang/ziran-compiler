#include "regexp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../pcre2.h"
/* The module translates patterns made at run time with the same code. */
#include "../../../modules/javascript/regexp_pattern.h"

enum { CHUNK = 0x8000 };

/* A RxScan with the options that PATTERN_COMPILE gives a pattern of code points. */
static int scan_points(void *context, const uint16_t *pattern, size_t length,
                       int caseless, uint32_t first, uint32_t last, RxSet *out) {
  Rx *rx = context;
  int error, done = 0, width = first > 0xffff ? 2 : 1;
  PCRE2_SIZE at;
  uint16_t *text = malloc((length + 1) * sizeof *text);
  uint16_t *units = malloc(2 * CHUNK * sizeof *units);
  pcre2_code *code = NULL;
  pcre2_match_data *match = NULL;
  if (text && units) {
    memcpy(text, pattern, length * sizeof *text);
    text[length] = '+';
    code = pcre2_compile(text, length + 1,
                         PCRE2_NEVER_BACKSLASH_C | PCRE2_UTF |
                             (caseless ? PCRE2_CASELESS : 0),
                         &error, &at, NULL);
    match = code ? pcre2_match_data_create_from_pattern(code, NULL) : NULL;
  }
  while (match && first <= last) {
    uint32_t count = last - first + 1 > CHUNK ? CHUNK : last - first + 1;
    for (uint32_t i = 0; i < count; i++) {
      uint32_t point = first + i;
      if (width == 1) {
        /* The engine reads a lone surrogate as the replacement character. */
        units[i] = point >= 0xd800 && point <= 0xdfff ? 0xfffd : (uint16_t)point;
      } else {
        units[2 * i] = (uint16_t)(0xd800 + ((point - 0x10000) >> 10));
        units[2 * i + 1] = (uint16_t)(0xdc00 + ((point - 0x10000) & 1023));
      }
    }
    PCRE2_SIZE start = 0;
    while (pcre2_match(code, units, count * width, start, 0, match, NULL) > 0) {
      const PCRE2_SIZE *pair = pcre2_get_ovector_pointer(match);
      rx_set_push(rx, out, first + (uint32_t)(pair[0] / width),
                  first + (uint32_t)(pair[1] / width) - 1);
      start = pair[1];
    }
    first += count;
    done = first > last;
  }
  pcre2_match_data_free(match);
  pcre2_code_free(code);
  free(units);
  free(text);
  return done;
}

void regexp_translate(const uint16_t *source, size_t length, const uint16_t *flags,
                      size_t flag_count, RegExpLiteral *out) {
  static const char letters[] = RX_LETTERS;
  *out = (RegExpLiteral){0};
  int mode = 0;
  for (size_t i = 0; i < flag_count; i++) {
    const char *letter =
        flags[i] && flags[i] < 128 ? strchr(letters, (int)flags[i]) : NULL;
    int bit = letter ? 1 << (letter - letters) : 0;
    if (!bit || (mode & bit)) {
      snprintf(out->error, sizeof out->error, "Invalid regular expression flags");
      return;
    }
    mode |= bit;
  }
  if ((mode & (RX_UNICODE | RX_SETS)) == (RX_UNICODE | RX_SETS)) {
    snprintf(out->error, sizeof out->error, "Invalid regular expression flags");
    return;
  }
  Rx rx;
  rx_translate(&rx, source, length, (unsigned)mode & RX_TEXT_FLAGS, scan_points, &rx);
  if (rx.error) {
    snprintf(out->error, sizeof out->error, "Invalid regular expression: %s", rx.error);
    rx_free(&rx);
    return;
  }
  out->shape = mode + (rx.leading ? LEADING_BIT : 0) + (double)rx.total * COUNT_BIT;
  out->options = RX_OPTIONS(mode);
  out->uncertain = rx.uncertain;
  out->group_count = rx_renumbered(&rx) ? rx.total : 0;
  out->parent_count = rx_nested(&rx) ? rx.engine : 0;
  out->engine_groups = rx.engine;
  out->name_count = rx.name_count;
  out->name = rx.name_count ? malloc(rx.name_count * sizeof *out->name) : NULL;
  for (size_t i = 0; out->name && i < rx.name_count; i++) {
    out->name[i] = (RegExpName){rx.name[i].start, rx.name[i].length, rx.name[i].group};
  }
  out->pattern = rx.out;
  out->length = rx.count;
  out->names = rx.names;
  out->groups = rx.group;
  out->parents = rx.parent;
  rx.out = rx.names = NULL;
  rx.group = rx.parent = NULL;
  rx_free(&rx);
}

int regexp_groups(double shape) {
  return (int)(shape / COUNT_BIT);
}

int regexp_from_start(double shape) {
  return (int)fmod(shape, COUNT_BIT) & LEADING_BIT;
}

void regexp_free(RegExpLiteral *literal) {
  free(literal->pattern);
  free(literal->names);
  free(literal->name);
  free(literal->groups);
  free(literal->parents);
}
