/* Validate radix prefixes and separators before normalizing to ZX numbers. */
static Text number(Parser *p, Text token) {
  size_t len = strlen(token);
  char *s = source_alloc(p->src->arena, len + 1);
  size_t n = 0;
  int prefix = len > 1 && token[0] == '0' && strchr("xXoObB", token[1]);
  int hex = prefix && strchr("xX", token[1]);
  for (size_t i = 0; i < len; i++) {
    if (token[i] != '_') {
      s[n++] = token[i];
      continue;
    }
    int left = i && (hex ? isxdigit((unsigned char)token[i - 1])
                         : isdigit((unsigned char)token[i - 1]));
    int right = hex ? isxdigit((unsigned char)token[i + 1])
                    : isdigit((unsigned char)token[i + 1]);
    if (!right || (!left && !(prefix && i == 2))) {
      fail(p, "misplaced digit separator");
    }
  }
  s[n] = 0;
  char *end;
  if (strpbrk(s, hex ? ".pP" : ".eE")) {
    double v = strtod(s, &end);
    if (*end || end == s || (hex && !strpbrk(s, "pP")) || v > 1.7976931348623157e308) {
      fail(p, "invalid float literal");
    }
    return format(p, "%.17g", v);
  }
  int base = prefix ? (hex ? 16 : strchr("bB", s[1]) ? 2 : 8) : s[0] == '0' ? 8 : 10;
  Text start = s + (prefix ? 2 : 0);
  unsigned long long v = strtoull(start, &end, base);
  unsigned long long significant = v;
  while (significant && !(significant & 1)) {
    significant >>= 1;
  }
  if (end == start || *end || significant > 9007199254740991ULL) {
    fail(p, "invalid or unsupported integer literal");
  }
  return format(p, "%llu", v);
}

static unsigned escape(Parser *p, Text *cursor, char delimiter) {
  Text s = *cursor;
  char c = *s++;
  Text codes = "abfnrtv\\";
  Text found = strchr(codes, c);
  if (found || c == delimiter) {
    *cursor = s;
    return found ? (unsigned)"\a\b\f\n\r\t\v\\"[found - codes] : (unsigned)c;
  }
  int oct = c >= '0' && c <= '7';
  if (oct) {
    s--;
  }
  int count = oct ? 3 : c == 'x' ? 2 : c == 'u' ? 4 : c == 'U' ? 8 : 0;
  if (!count) {
    fail(p, "invalid escape");
  }
  unsigned value = 0;
  for (int k = 0; k < count; k++) {
    unsigned char d = *s++;
    if (!isxdigit(d) || (oct && d > '7')) {
      fail(p, "invalid escape digit");
    }
    value = value * (oct ? 8 : 16) + (isdigit(d) ? d - '0' : tolower(d) - 'a' + 10);
  }
  if ((oct && value > 255) || value > 0x10ffff ||
      (value >= 0xd800 && value <= 0xdfff)) {
    fail(p, "invalid escape value");
  }
  *cursor = s;
  return value;
}

static Text rune(Parser *p, Text s) {
  unsigned value = (unsigned char)*s++;
  if (value == '\\') {
    value = escape(p, &s, '\'');
  } else if (value >= 128) {
    int tail = value < 224 ? 1 : value < 240 ? 2 : 3;
    value &= 127 >> (tail + 1);
    while (tail--) {
      if ((*s & 192) != 128) {
        fail(p, "invalid UTF-8");
      }
      value = value * 64 + (*s++ & 63);
    }
  }
  if (!same(s, "'")) {
    fail(p, "expected one rune");
  }
  return format(p, "%u", value);
}

static Text string_literal(Parser *p, Text token) {
  Text s = token + 1;
  char quote = *token;
  char *out = source_alloc(p->src->arena, strlen(token) * 6 + 3);
  char *d = out;
  *d++ = '"';
  while (*s != quote) {
    unsigned v = (unsigned char)*s++;
    if (quote == '`' && v == '\r') {
      continue;
    }
    if (v == '\\' && quote != '`') {
      int byte = *s == 'x' || isdigit((unsigned char)*s);
      v = escape(p, &s, quote);
      if (byte && v >= 128) {
        fail(p, "non-ASCII byte escape in string");
      }
    } else if (v >= 128) {
      *d++ = (char)v;
      continue;
    }
    if (v > 65535) {
      v -= 65536;
      d += sprintf(d, "\\u%04x", 0xd800 + (v >> 10));
      v = 0xdc00 + (v & 1023);
    }
    if (v < 32 || v >= 127 || v == '"' || v == '\\') {
      d += sprintf(d, "\\u%04x", v);
    } else {
      *d++ = (char)v;
    }
  }
  *d++ = '"';
  *d = 0;
  return out;
}
