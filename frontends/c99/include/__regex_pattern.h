#ifndef ZIRAN_C_REGEX_PATTERN_H
#define ZIRAN_C_REGEX_PATTERN_H

/* Encode literal bytes explicitly, even inside bracket expressions. This keeps
   the engine's escapes, custom groups and lazy operators out of BRE and ERE. */
struct __c_rx_pattern {
  char *bytes;
  size_t used, capacity;
  int error;
};

static inline void __c_rx_emit(struct __c_rx_pattern *p, int c) {
  if (p->error) {
    return;
  }
  if (p->used == p->capacity) {
    if (p->capacity > SIZE_MAX / 2) {
      p->error = REG_ESPACE;
      return;
    }
    size_t capacity = p->capacity ? p->capacity * 2 : 64;
    char *bytes = realloc(p->bytes, capacity);
    if (!bytes) {
      p->error = REG_ESPACE;
      return;
    }
    p->bytes = bytes;
    p->capacity = capacity;
  }
  p->bytes[p->used++] = (char)c;
}

static inline void __c_rx_escape(struct __c_rx_pattern *p, int c) {
  __c_rx_emit(p, '\\');
  __c_rx_emit(p, c);
}

static inline void __c_rx_byte(struct __c_rx_pattern *p, unsigned char c) {
  const char *digits = "0123456789abcdef";
  __c_rx_escape(p, 'x');
  __c_rx_emit(p, digits[c >> 4]);
  __c_rx_emit(p, digits[c & 15]);
}

static inline int __c_rx_collating(const char *name) {
  if (name[0] && !name[1]) {
    return (unsigned char)name[0];
  }
  static const char *const symbols[] = {"NUL",
                                        "alert",
                                        "backspace",
                                        "tab",
                                        "newline",
                                        "vertical-tab",
                                        "form-feed",
                                        "carriage-return",
                                        "space",
                                        "hyphen",
                                        "period",
                                        "left-square-bracket",
                                        "right-square-bracket",
                                        "backslash"};
  static const unsigned char values[] = {0,  7,  8,  9,  10, 11, 12,
                                         13, 32, 45, 46, 91, 93, 92};
  for (size_t i = 0; i < sizeof values; i++) {
    if (!strcmp(name, symbols[i])) {
      return values[i];
    }
  }
  return -1;
}

/* Read one bracket member. Class names denote a set, all other elements
   denote a single byte and can participate in a range. */
static inline int __c_rx_member(const char *s, size_t n, size_t *cursor, wctype_t *cls,
                                int *value) {
  size_t i = *cursor;
  *cls = 0;
  *value = (unsigned char)s[i++];
  if (*value == '[' && i < n && (s[i] == ':' || s[i] == '=' || s[i] == '.')) {
    int kind = s[i++];
    size_t from = i;
    while (i + 1 < n && !(s[i] == kind && s[i + 1] == ']')) {
      i++;
    }
    if (i + 1 >= n) {
      return REG_EBRACK;
    }
    char name[32];
    if (i - from >= sizeof name) {
      return kind == ':' ? REG_ECTYPE : REG_ECOLLATE;
    }
    memcpy(name, s + from, i - from);
    name[i - from] = 0;
    if (kind == ':') {
      *cls = wctype(name);
      if (!*cls) {
        return REG_ECTYPE;
      }
    } else {
      *value = __c_rx_collating(name);
      if (*value < 0) {
        return REG_ECOLLATE;
      }
    }
    i += 2;
  }
  *cursor = i;
  return 0;
}

static inline int __c_rx_bracket(struct __c_rx_pattern *p, const char *s, size_t n,
                                 size_t *cursor, int flags) {
  size_t i = *cursor;
  if (n - i >= 6 && (!memcmp(s + i, "[:<:]]", 6) || !memcmp(s + i, "[:>:]]", 6))) {
    __c_rx_escape(p, s[i + 2]);
    *cursor = i + 6;
    return p->error;
  }
  int negative = i < n && s[i] == '^';
  i += negative;
  __c_rx_emit(p, '[');
  if (negative) {
    __c_rx_emit(p, '^');
    if (flags & REG_NEWLINE) {
      __c_rx_byte(p, '\n');
    }
  }
  int first = 1;
  while (i < n) {
    if (s[i] == ']' && !first) {
      __c_rx_emit(p, ']');
      *cursor = i + 1;
      return p->error;
    }
    if (!first && s[i] == '-' && i + 1 < n && s[i + 1] != ']') {
      return REG_ERANGE;
    }
    first = 0;
    wctype_t cls;
    int low;
    int error = __c_rx_member(s, n, &i, &cls, &low);
    if (error) {
      return error;
    }
    if (cls) {
      for (int b = 0; b < 128; b++) {
        if (iswctype(b, cls)) {
          __c_rx_byte(p, b);
        }
      }
    } else {
      __c_rx_byte(p, low);
      if (i + 1 < n && s[i] == '-' && s[i + 1] != ']') {
        i++;
        int high;
        error = __c_rx_member(s, n, &i, &cls, &high);
        if (error) {
          return error;
        }
        if (cls || high < low) {
          return REG_ERANGE;
        }
        __c_rx_emit(p, '-');
        __c_rx_byte(p, high);
      }
    }
  }
  return REG_EBRACK;
}

static inline int __c_rx_count(const char *s, size_t n, size_t *pos) {
  int number = 0;
  while (*pos < n && s[*pos] >= '0' && s[*pos] <= '9') {
    if (number <= 255) {
      number = number * 10 + s[*pos] - '0';
    }
    (*pos)++;
  }
  return number;
}

static inline int __c_rx_interval(struct __c_rx_pattern *p, const char *s, size_t n,
                                  size_t *cursor, int ere, int *zero) {
  size_t begin = *cursor, i = begin;
  int low = __c_rx_count(s, n, &i), high = low;
  if (i == begin) {
    return ere && (i >= n || s[i] != ',') ? REG_BADRPT : REG_BADBR;
  }
  if (i < n && s[i] == ',') {
    i++;
    size_t before = i;
    high = __c_rx_count(s, n, &i);
    if (before == i) {
      high = -1;
    }
  }
  size_t stop = i;
  while (i < n && (s[i] != '}' || (!ere && (i == begin || s[i - 1] != '\\')))) {
    i++;
  }
  if (i == n) {
    return REG_EBRACE;
  }
  if (i - stop != (size_t)!ere || low > 255 || high > 255 ||
      (high >= 0 && high < low)) {
    return REG_BADBR;
  }
  *cursor = i + 1;
  *zero = high == 0;
  __c_rx_emit(p, '{');
  for (i = begin; i < stop; i++) {
    __c_rx_emit(p, s[i]);
  }
  __c_rx_emit(p, '}');
  return p->error;
}

static inline int __c_rx_translate(struct __c_rx_pattern *p, const char *s, size_t n,
                                   int flags) {
  int ere = !!(flags & REG_EXTENDED), gnu = !!(flags & REG_GNU);
  int capture[ZX_REGEX_MAX_GROUPS], prior[ZX_REGEX_MAX_GROUPS];
  int closed[ZX_REGEX_MAX_GROUPS] = {0};
  int depth = 0, groups = 0, atoms = 0, repeatable = 0, alternative = 0;
  size_t i = 0;
  while (i < n && !p->error) {
    int c = (unsigned char)s[i++];
    if (flags & REG_NOSPEC) {
      __c_rx_byte(p, c);
      atoms++;
      continue;
    }
    int escaped = c == '\\';
    if (escaped) {
      if (i == n) {
        return REG_EESCAPE;
      }
      c = (unsigned char)s[i++];
    }
    int group_syntax = ere != escaped;
    int operator_syntax =
        (ere && !escaped) || (!ere && gnu && escaped && (atoms || c == '|'));
    if (c == '(' && group_syntax) {
      if (groups + 1 >= ZX_REGEX_MAX_GROUPS) {
        return REG_ESPACE;
      }
      prior[depth] = atoms;
      capture[depth++] = ++groups;
      atoms = 0;
      alternative = 0;
      repeatable = 0;
      __c_rx_emit(p, c);
      continue;
    }
    if (c == ')' && group_syntax && (depth || !ere)) {
      if (!depth) {
        return REG_EPAREN;
      }
      if (alternative) {
        return REG_EMPTY;
      }
      closed[capture[--depth]] = 1;
      atoms = prior[depth];
      __c_rx_emit(p, ')');
    } else if (c == '|' && operator_syntax) {
      if (!atoms) {
        return REG_EMPTY;
      }
      __c_rx_emit(p, '|');
      alternative = 1;
      repeatable = 0;
      atoms = 0;
      continue;
    } else if ((c == '*' && !escaped && (ere || (atoms && !(i == 2 && s[0] == '^')))) ||
               ((c == '+' || c == '?') && operator_syntax) ||
               (c == '{' && group_syntax)) {
      if (!repeatable) {
        return REG_BADRPT;
      }
      if (c == '{') {
        int zero = 0;
        int error = __c_rx_interval(p, s, n, &i, ere, &zero);
        if (error) {
          return error;
        }
        if (zero) {
          atoms--;
        }
      } else {
        __c_rx_emit(p, c);
      }
      repeatable = 0;
      continue;
    } else if (!escaped && c == '[') {
      int error = __c_rx_bracket(p, s, n, &i, flags);
      if (error) {
        return error;
      }
    } else if (!escaped && c == '^' && (ere || !atoms)) {
      __c_rx_emit(p, '^');
      repeatable = 0;
      atoms++;
      alternative = 0;
      continue;
    } else if (!escaped &&
               (c == '.' ||
                (c == '$' &&
                 (ere || i == n || (i + 1 < n && s[i] == '\\' && s[i + 1] == ')'))))) {
      __c_rx_emit(p, c);
    } else if (escaped && c >= '1' && c <= '9' && (!ere || gnu)) {
      if (!closed[c - '0']) {
        return REG_ESUBREG;
      }
      __c_rx_escape(p, c);
    } else if (escaped && (c == '`' || c == '\'')) {
      if (!gnu) {
        return REG_EESCAPE;
      }
      __c_rx_escape(p, c == '`' ? 'A' : 'Z');
    } else if (escaped && gnu && c == 'e') {
      __c_rx_byte(p, 27);
    } else if (escaped && gnu && (c == 'w' || c == 'W')) {
      __c_rx_emit(p, '[');
      if (c == 'W') {
        __c_rx_emit(p, '^');
      }
      const char *word = "a-zA-Z0-9";
      while (*word) {
        __c_rx_emit(p, *word++);
      }
      __c_rx_emit(p, ']');
    } else if (escaped &&
               (c == '<' || c == '>' || (gnu && c && strchr("bBsSnrtvfa", c)))) {
      __c_rx_escape(p, c);
    } else {
      if (escaped && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
        return REG_EESCAPE;
      }
      __c_rx_byte(p, c);
    }
    atoms++;
    repeatable = 1;
    alternative = 0;
  }
  if (p->error) {
    return p->error;
  }
  if (depth) {
    return REG_EPAREN;
  }
  return atoms ? 0 : REG_EMPTY;
}
#endif
