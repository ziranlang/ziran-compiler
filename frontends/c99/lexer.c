#include "c99.h"
#include "../../../../modules/math/decimal.h"
#include "../../core/punctuation.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static const struct {
  char name[12];
  int kind;
} keywords[] = {{"auto", C_KW_AUTO},         {"break", C_KW_BREAK},
                {"case", C_KW_CASE},         {"char", C_KW_CHAR},
                {"const", C_KW_CONST},       {"continue", C_KW_CONTINUE},
                {"default", C_KW_DEFAULT},   {"do", C_KW_DO},
                {"double", C_KW_DOUBLE},     {"else", C_KW_ELSE},
                {"enum", C_KW_ENUM},         {"extern", C_KW_EXTERN},
                {"float", C_KW_FLOAT},       {"for", C_KW_FOR},
                {"goto", C_KW_GOTO},         {"if", C_KW_IF},
                {"inline", C_KW_INLINE},     {"_Noreturn", C_KW_NORETURN},
                {"int", C_KW_INT},           {"long", C_KW_LONG},
                {"register", C_KW_REGISTER}, {"restrict", C_KW_RESTRICT},
                {"return", C_KW_RETURN},     {"short", C_KW_SHORT},
                {"signed", C_KW_SIGNED},     {"sizeof", C_KW_SIZEOF},
                {"static", C_KW_STATIC},     {"struct", C_KW_STRUCT},
                {"switch", C_KW_SWITCH},     {"typedef", C_KW_TYPEDEF},
                {"union", C_KW_UNION},       {"unsigned", C_KW_UNSIGNED},
                {"void", C_KW_VOID},         {"volatile", C_KW_VOLATILE},
                {"while", C_KW_WHILE},       {"_Bool", C_KW_BOOL},
                {"_Complex", C_KW_COMPLEX},  {"_Imaginary", C_KW_IMAGINARY},
                {"__zx_value", C_KW_VALUE}};

static void grow_tokens(C99 *c) {
  if (c->capacity_tokens > SIZE_MAX / sizeof *c->tokens / 2) {
    zx_error("too many C tokens");
  }
  size_t capacity = c->capacity_tokens ? c->capacity_tokens * 2 : 256;
  CTok *tokens = realloc(c->tokens, capacity * sizeof *tokens);
  if (!tokens) {
    zx_error("out of memory");
  }
  memset(tokens + c->count, 0, (capacity - c->count) * sizeof *tokens);
  c->tokens = tokens;
  c->capacity_tokens = capacity;
}

/* Decode a decimal literal once, in the C locale, on every compiler host.
 * Repeated scaling by ten can move a constant by several binary64 units.
 * Keep a short fast path where both operands are exactly representable. */
static double decimal_literal(const char *text, char **end) {
  static const double powers[] = {1,
                                  10,
                                  100,
                                  1000,
                                  10000,
                                  100000,
                                  1000000,
                                  10000000,
                                  100000000,
                                  1000000000,
                                  10000000000,
                                  100000000000,
                                  1000000000000,
                                  10000000000000,
                                  100000000000000,
                                  1000000000000000};
  const char *p = text;
  int point = 0;
  int64_t exponent = 0;
  char digits[ZIRAN_DECIMAL_DIGITS + 1];
  size_t used = 0;
  uint64_t value = 0;
  while ((*p >= '0' && *p <= '9') || (!point && *p == '.')) {
    if (*p == '.') {
      point = 1;
    } else {
      exponent -= point;
      if (used || *p != '0') {
        if (used < sizeof digits) {
          if (used < 15) {
            value = value * 10 + (*p - '0');
          }
          digits[used++] = *p;
        } else {
          exponent++;
          if (*p != '0') {
            digits[used - 1] = '1';
          }
        }
      }
    }
    p++;
  }
  if (p == text || (p == text + 1 && point)) {
    *end = (char *)text;
    return 0;
  }
  if (*p == 'e' || *p == 'E') {
    const char *q = p + 1;
    int negative = *q == '-';
    if (negative || *q == '+') {
      q++;
    }
    if (*q >= '0' && *q <= '9') {
      int64_t scale = 0;
      do {
        if (scale <= UINT32_MAX) {
          scale = 10 * scale + (*q - '0');
        }
        q++;
      } while (*q >= '0' && *q <= '9');
      exponent += negative ? -scale : scale;
      p = q;
    }
  }
  *end = (char *)p;
  if (!used) {
    return 0;
  }
  if (used <= 15 && exponent >= -15 && exponent <= 15) {
    return exponent < 0 ? (double)value / powers[-exponent]
                        : (double)value * powers[exponent];
  }
  return ziran_decimal(digits, used, exponent);
}

/* Decode the same spelling in the lexer and after preprocessor token pasting. */
int c99_number_token(CTok *t) {
  const char *spelling = t->text;
  char *end;
  errno = 0;
  unsigned long long value = strtoull(spelling, &end, 0);
  if (end != spelling && errno != ERANGE) {
    const char *suffix = end;
    int is_unsigned = *suffix == 'u' || *suffix == 'U';
    suffix += is_unsigned;
    int longs = 0;
    if (*suffix == 'l' || *suffix == 'L') {
      longs = 1;
      char letter = *suffix++;
      if (*suffix == letter) {
        longs++;
        suffix++;
      }
    }
    if (!is_unsigned && (*suffix == 'u' || *suffix == 'U')) {
      is_unsigned = 1;
      suffix++;
    }
    if (!*suffix) {
      if (!longs && !is_unsigned && value <= INT32_MAX) {
        t->literal_kind = C_INT;
      } else if (!longs && (is_unsigned || spelling[0] == '0') && value <= UINT32_MAX) {
        t->literal_kind = C_UINT;
      } else if (!is_unsigned && value <= INT64_MAX) {
        t->literal_kind = longs == 2 ? C_LLONG : C_LONG;
      } else if (is_unsigned || spelling[0] == '0') {
        t->literal_kind = longs == 2 ? C_ULLONG : C_ULONG;
      } else {
        return 0;
      }
      t->kind = C_TOK_INT;
      t->value.integer = value;
      return 1;
    }
  }

  int hex = spelling[0] == '0' && (spelling[1] == 'x' || spelling[1] == 'X');
  if (!strchr(spelling, '.') && !strpbrk(spelling, hex ? "pP" : "eE")) {
    return 0;
  }
  double floating = hex ? strtod(spelling, &end) : decimal_literal(spelling, &end);
  if (end == spelling) {
    return 0;
  }
  int single = *end == 'f' || *end == 'F';
  if (single || *end == 'l' || *end == 'L') {
    end++;
  }
  if (*end) {
    return 0;
  }
  t->kind = C_TOK_FLOAT;
  t->literal_kind = single ? C_FLOAT : C_DOUBLE;
  t->value.number = single ? (double)strtof(spelling, NULL) : floating;
  return 1;
}

/* Seed each frontend with the language keywords. Other names may displace one
 * another, but their spellings live in the arena for as long as the tokens. */
enum { WORD_SLOTS = 1024 };

_Static_assert(sizeof keywords / sizeof *keywords < WORD_SLOTS,
               "reserve a slot for names");

typedef struct C99Word {
  const char *text;
  size_t length;
  int kind;
} Word;

/* A dot ends an identifier. Bytes 128..255 are zero and continue it.
   Universal character names still need decoding at the backslash. */
static const char word_class[256] =
    "................................" /* control bytes */
    "................0123456789......" /* space through ? */
    ".ABCDEFGHIJKLMNOPQRSTUVWXYZ...._"
    ".abcdefghijklmnopqrstuvwxyz.....";

static unsigned word_hash(const char *text, size_t length) {
  unsigned hash = 0;
  for (size_t i = 0; i < length; i++) {
    hash = hash * 33 + (unsigned char)text[i];
  }
  return hash;
}

static Word *word_slot(Word *words, const char *text, size_t length, unsigned hash) {
  for (size_t at = hash % WORD_SLOTS;; at = (at + 1) % WORD_SLOTS) {
    Word *word = &words[at];
    if (!word->text || (word->length == length && !memcmp(word->text, text, length))) {
      return word;
    }
    if (word->kind == C_TOK_NAME) {
      word->text = NULL;
      return word;
    }
  }
}

static int escape(int ch) {
  switch (ch) {
  case 'n':
    return '\n';
  case 't':
    return '\t';
  case 'r':
    return '\r';
  case 'a':
    return '\a';
  case 'b':
    return '\b';
  case 'f':
    return '\f';
  case 'v':
    return '\v';
  case 'e':
    return 27;
  case '0':
  case '1':
  case '2':
  case '3':
  case '4':
  case '5':
  case '6':
  case '7':
    return -1; /* octal handled by the caller */
  default:
    return ch;
  }
}

static int read_escape(C99 *c, const char *at, size_t length, size_t *used) {
  size_t i = 1;
  if (at[i] == 'x') {
    i++;
    unsigned value = 0;
    while (i < length && isxdigit((unsigned char)at[i])) {
      int digit = at[i] <= '9' ? at[i] - '0' : (at[i] | 32) - 'a' + 10;
      value = value * 16 + (unsigned)digit;
      i++;
    }
    if (i == 2) {
      source_error(&(Source){c->file, "", 0, NULL}, c->line,
                   "\\x used with no hex digits");
    }
    *used = i;
    return (int)value;
  }
  if (at[i] >= '0' && at[i] <= '7') {
    unsigned value = 0;
    int digits = 0;
    while (i < length && digits < 3 && at[i] >= '0' && at[i] <= '7') {
      value = value * 8 + (unsigned)(at[i] - '0');
      i++;
      digits++;
    }
    *used = i;
    return (int)value;
  }
  *used = 2;
  return escape(at[i]);
}

static unsigned universal(C99 *c, const char *text, size_t length, size_t *used) {
  size_t n = text[1] == 'u' ? 6 : 10;
  unsigned value = 0;
  for (size_t i = 2; i < n; i++) {
    if (i >= length || !isxdigit((unsigned char)text[i])) {
      c99_error(c, c->line, c->file, "incomplete universal character name");
    }
    value = value * 16 + (text[i] <= '9' ? text[i] - '0' : (text[i] | 32) - 'a' + 10);
  }
  if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff) ||
      (value < 0xa0 && value != '$' && value != '@' && value != '`')) {
    c99_error(c, c->line, c->file, "invalid universal character name");
  }
  *used = n;
  return value;
}

static size_t encode_scalar(C99 *c, char *dest, unsigned value) {
  if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
    c99_error(c, c->line, c->file, "invalid character code");
  }
  if (value < 128) {
    dest[0] = (char)value;
    return 1;
  }
  size_t n = value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
  for (size_t j = n - 1; j > 0; --j) {
    dest[j] = (char)(0x80 | (value & 63));
    value >>= 6;
  }
  dest[0] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | value);
  return n;
}

/* Preserve UTF-8 through adjacent literal concatenation, including embedded NULs. */
static void read_bytes(C99 *c, const char *at, size_t length, int wide, char **out,
                       size_t *out_length) {
  char *bytes = source_alloc(&c->frontend->arena, length * 2 + 1);
  size_t used = 0;
  for (size_t i = 0; i < length;) {
    if (at[i] != '\\') {
      bytes[used++] = at[i++];
      continue;
    }
    size_t n;
    int ucn = at[i + 1] == 'u' || at[i + 1] == 'U';
    unsigned value = ucn ? universal(c, at + i, length - i, &n)
                         : (unsigned)read_escape(c, at + i, length - i, &n);
    i += n;
    if (ucn || wide) {
      used += encode_scalar(c, bytes + used, value);
    } else {
      bytes[used++] = (char)value;
    }
  }
  bytes[used] = 0;
  *out = bytes;
  *out_length = used;
}

unsigned c99_scalar(C99 *c, const char *bytes, size_t length, size_t *index) {
  unsigned lead = (unsigned char)bytes[(*index)++];
  if (lead < 128) {
    return lead;
  }
  unsigned n = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
  unsigned value = lead & (0x3f >> n);
  if (lead < 0xc2 || lead > 0xf4 || length - *index < n) {
    c99_error(c, c->line, c->file, "invalid UTF-8 in wide literal");
  }
  for (unsigned k = 0; k < n; k++) {
    unsigned part = (unsigned char)bytes[(*index)++];
    if ((part & 0xc0) != 0x80) {
      c99_error(c, c->line, c->file, "invalid UTF-8 continuation");
    }
    value = value * 64 + (part & 63);
  }
  if ((n == 2 && value < 0x800) || (n == 3 && value < 0x10000) || value > 0x10ffff ||
      (value >= 0xd800 && value <= 0xdfff)) {
    c99_error(c, c->line, c->file, "invalid UTF-8 scalar");
  }
  return value;
}

/* Replace trigraphs before splicing. Keep the physical line count by moving
 * removed newlines to the end of the logical line, outside all its tokens. */
static const char *logical_lines(C99 *c, const char *text, size_t *length) {
  const char *codes = "=/'()!<>-", *replacements = "#\\^[]|{}~";
  /* A question mark in a conditional or an ordinary string escape needs
   * no translation. Only copy the input once an actual edit is required. */
  char *result = NULL;
  size_t first = 0, start = 0, out = 0, spliced = 0;
  while (first < *length) {
    /* A zero byte after either XOR marks a possible edit. Check candidates
     * at their original offsets so trigraphs and CRLF can cross the word. */
    size_t end = *length;
    if (!spliced && end - first >= sizeof(uint64_t)) {
      uint64_t word;
      memcpy(&word, text + first, sizeof word);
      uint64_t q = word ^ UINT64_C(0x3f3f3f3f3f3f3f3f);
      uint64_t b = word ^ UINT64_C(0x5c5c5c5c5c5c5c5c);
      const uint64_t ones = UINT64_C(0x0101010101010101);
      if (!((((q - ones) & ~q) | ((b - ones) & ~b)) & UINT64_C(0x8080808080808080))) {
        first += sizeof word;
        continue;
      }
      end = first + sizeof word;
    }
    do {
      size_t at = first;
      char ch = text[first++];
      if (ch == '?' && c->linux_c != 1 && *length - at >= 3 && text[first] == '?' &&
          text[first + 1]) {
        const char *code = strchr(codes, text[first + 1]);
        if (code) {
          ch = replacements[code - codes];
          first += 2;
        }
      }
      if (ch == '\\' && first < *length) {
        size_t next = first + (text[first] == '\r');
        if (next < *length && text[next] == '\n') {
          first = next + 1;
          spliced++;
          ch = 0;
        }
      }
      if (first == at + 1 && !(spliced && ch == '\n')) {
        continue;
      }
      /* Copy whole unchanged spans between edits. Resume the word scan
         once the physical line count has caught up. */
      if (!result) {
        result = source_alloc(&c->frontend->arena, *length + 1);
      }
      memcpy(result + out, text + start, at - start);
      out += at - start;
      start = first;
      if (ch) {
        result[out++] = ch;
        if (ch == '\n') {
          memset(result + out, '\n', spliced);
          out += spliced;
          spliced = 0;
          break;
        }
      }
    } while (first < end);
  }
  if (!result) {
    return text;
  }
  memcpy(result + out, text + start, first - start);
  out += first - start;
  result[out] = 0;
  *length = out;
  return result;
}

/* Headers and command-line definitions use the same arena as the source.
   Only immutable spellings and their lexical kinds cross file boundaries. */
static Word *known_words(C99 *c) {
  Word *words = c->frontend->c99_words;
  if (!words) {
    words = source_alloc(&c->frontend->arena, WORD_SLOTS * sizeof *words);
    for (size_t k = 0; k < sizeof keywords / sizeof *keywords; k++) {
      const char *name = keywords[k].name;
      size_t n = strlen(name);
      *word_slot(words, name, n, word_hash(name, n)) =
          (Word){name, n, keywords[k].kind};
    }
    c->frontend->c99_words = words;
  }
  return words;
}

/* Append the tokens from byte i on, until there are `stop` of them. Return the end of
   the last one. */
static size_t read_tokens(C99 *c, const char *path, const char *text, size_t length,
                          size_t i, size_t stop) {
  Word *words = known_words(c);
  char *digits = NULL;
  size_t digits_left = 0;
  while (i < length && c->count != stop) {
    char ch = text[i];
    if (ch == '\n') {
      c->line++;
      i++;
      continue;
    }
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\v' || ch == '\f') {
      i++;
      continue;
    }
    if (ch == '/' && i + 1 < length && text[i + 1] == '/') {
      while (i < length && text[i] != '\n') {
        i++;
      }
      continue;
    }
    if (ch == '/' && i + 1 < length && text[i + 1] == '*') {
      size_t start_line = c->line;
      i += 2;
      while (i + 1 < length && !(text[i] == '*' && text[i + 1] == '/')) {
        if (text[i] == '\n') {
          c->line++;
        }
        i++;
      }
      if (i + 1 >= length) {
        source_error(&(Source){path, "", 0, NULL}, start_line, "unterminated comment");
      }
      i += 2;
      continue;
    }
    if (c->count == c->capacity_tokens) {
      grow_tokens(c);
    }
    CTok *t = &c->tokens[c->count++];
    t->line = c->line;
    t->column = i;
    t->blank = c99_blank_before(text, i);
    t->file = path;
    int wide =
        ch == 'L' && i + 1 < length && (text[i + 1] == '"' || text[i + 1] == '\'');
    if (wide) {
      ch = text[++i];
    }
    /* Test ASCII letters directly. The portable C locale otherwise needs
     * several function calls for each byte of every identifier. */
    unsigned first = (unsigned char)ch;
    if ((first | 32u) - 'a' < 26u || first == '_' || first >= 128 ||
        (ch == '\\' && i + 1 < length && (text[i + 1] == 'u' || text[i + 1] == 'U'))) {
      size_t start = i;
      unsigned hash = 0;
      if (first != '\\') {
        hash = first;
        i++;
      }
      int escaped = 0;
      while (i < length) {
        unsigned byte = (unsigned char)text[i];
        if (word_class[byte] != '.') {
          hash = hash * 33 + byte;
          i++;
        } else if (text[i] == '\\' && i + 1 < length &&
                   (text[i + 1] == 'u' || text[i + 1] == 'U')) {
          size_t n;
          universal(c, text + i, length - i, &n);
          i += n;
          escaped = 1;
        } else {
          break;
        }
      }
      const char *name = text + start;
      size_t name_length = i - start;
      if (escaped) {
        char *decoded;
        read_bytes(c, name, name_length, 0, &decoded, &name_length);
        name = decoded;
        hash = word_hash(name, name_length);
      }
      Word *word = word_slot(words, name, name_length, hash);
      if (!word->text) {
        if (!escaped) {
          name = source_text(&c->frontend->arena, name, name_length);
        }
        *word = (Word){name, name_length, C_TOK_NAME};
      }
      t->kind = word->kind;
      t->text = word->text;
      t->length = name_length;
      continue;
    }
    if (first - '0' < 10u ||
        (ch == '.' && i + 1 < length && (unsigned char)text[i + 1] - '0' < 10u)) {
      size_t start = i;
      int is_float = 0;
      unsigned decimal = 0;
      size_t decimal_end = start;
      if (ch == '0' && i + 1 < length && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
        i += 2;
        while (i < length && (isxdigit((unsigned char)text[i]) || text[i] == '.')) {
          if (text[i] == '.') {
            is_float = 1;
          }
          i++;
        }
        if (i < length && (text[i] == 'p' || text[i] == 'P')) {
          is_float = 1;
          i++;
          if (i < length && (text[i] == '+' || text[i] == '-')) {
            i++;
          }
          while (i < length && (unsigned char)text[i] - '0' < 10u) {
            i++;
          }
        }
      } else {
        /* Accumulate while scanning. Only use the result for at most nine
         * digits, so unsigned wrap on longer spellings is immaterial. */
        while (i < length && (unsigned char)text[i] - '0' < 10u) {
          decimal = decimal * 10 + (text[i++] - '0');
        }
        decimal_end = i;
        if (i < length && text[i] == '.') {
          is_float = 1;
          do {
            i++;
          } while (i < length &&
                   ((unsigned char)text[i] - '0' < 10u || text[i] == '.'));
        }
        if (i < length && (text[i] == 'e' || text[i] == 'E')) {
          size_t ahead = i + 1;
          if (ahead < length && (text[ahead] == '+' || text[ahead] == '-')) {
            ahead++;
          }
          if (ahead < length && (unsigned char)text[ahead] - '0' < 10u) {
            is_float = 1;
            i = ahead;
            while (i < length && (unsigned char)text[i] - '0' < 10u) {
              i++;
            }
          }
        }
      }
      if (is_float && i < length && (text[i] == 'f' || text[i] == 'F')) {
        i++;
      }
      while (i < length &&
             (text[i] == 'u' || text[i] == 'U' || text[i] == 'l' || text[i] == 'L')) {
        i++;
      }
      t->kind = C_TOK_INT;
      t->length = i - start;
      size_t digit_count = decimal_end - start;
      int unsigned_suffix = i == decimal_end + 1 &&
                            (text[decimal_end] == 'u' || text[decimal_end] == 'U');
      if ((i == decimal_end || unsigned_suffix) && digit_count <= 9 &&
          (ch != '0' || digit_count == 1)) {
        /* Keep exact, NUL-terminated spellings for macro expansion. Pack
         * them into zero-filled arena storage instead of allocating per token. */
        if (digits_left <= t->length) {
          digits_left = length < 1024 || stop == 1 ? 64 : 1024;
          digits = source_alloc(&c->frontend->arena, digits_left);
        }
        memcpy(digits, text + start, t->length);
        t->text = digits;
        digits += t->length + 1;
        digits_left -= t->length + 1;
        t->literal_kind = unsigned_suffix ? C_UINT : C_INT;
        t->value.integer = decimal;
        continue;
      }
      t->text = source_text(&c->frontend->arena, text + start, t->length);
      if (!c99_number_token(t)) {
        /* Token pasting may supply a suffix, as in UINT64_C(18446744073709551615). */
        t->kind = C_TOK_PP_NUMBER;
      }
      continue;
    }
    if (ch == '"' || ch == '\'') {
      int quote = ch, escaped = 0;
      size_t start = i;
      i++;
      while (i < length && text[i] != quote) {
        if (text[i] == '\\') {
          escaped = 1;
          i += 2;
          continue;
        }
        if (text[i] == '\n') {
          source_error(&(Source){path, "", 0, NULL}, c->line, "unterminated %s",
                       quote == '\'' ? "character constant" : "string literal");
        }
        i++;
      }
      if (i >= length) {
        source_error(&(Source){path, "", 0, NULL}, c->line, "unterminated %s",
                     quote == '\'' ? "character constant" : "string literal");
      }
      const char *body = text + start + 1;
      size_t body_length = i - start - 1;
      char *bytes = NULL;
      size_t bytes_length = 0;
      if (escaped) {
        read_bytes(c, body, body_length, wide, &bytes, &bytes_length);
      } else {
        bytes = source_text(&c->frontend->arena, body, body_length);
        bytes_length = body_length;
      }
      CQuoted *quoted = source_alloc(&c->frontend->arena, sizeof *quoted);
      i++;
      if (quote == '\'') {
        size_t cursor = 0;
        unsigned value = wide && bytes_length
                             ? c99_scalar(c, bytes, bytes_length, &cursor)
                             : (unsigned char)bytes[0];
        if (c->linux_c && !wide && bytes_length > 1) {
          /* As GCC and Clang have it: an int of the last four characters. */
          for (size_t k = 1; k < bytes_length; k++) {
            value = value << 8 | (unsigned char)bytes[k];
          }
          wide = 1;
        } else if (!bytes_length || (wide ? cursor : 1) != bytes_length) {
          source_error(&(Source){path, "", 0, NULL}, c->line,
                       "character constants hold one character");
        }
        t->kind = C_TOK_CHAR;
        quoted->character = value;
      } else {
        t->kind = C_TOK_STRING;
      }
      t->text = bytes;
      t->length = bytes_length;
      t->literal_kind = wide ? C_INT : C_CHAR;
      quoted->spelling = text + t->column;
      quoted->length = i - t->column;
      t->value.quoted = quoted;
      continue;
    }

    /* Group by first byte, longest first within each group. Index zero
     * skips the search entirely for single-byte delimiters. */
    static const struct {
      char spelling[5];
      int kind;
    } operators[] = {
        {"", 0},
        {"!=", C_TOK_NOT_EQUAL},
        {"##", C_TOK_HASH_HASH},
        {"%:%:", C_TOK_HASH_HASH},
        {"%>", '}'},
        {"%:", '#'},
        {"%=", C_TOK_PERCENT_ASSIGN},
        {"&&", C_TOK_LOGICAL_AND},
        {"&=", C_TOK_AND_ASSIGN},
        {"*=", C_TOK_STAR_ASSIGN},
        {"++", C_TOK_INCREMENT},
        {"+=", C_TOK_PLUS_ASSIGN},
        {"->", C_TOK_ARROW},
        {"--", C_TOK_DECREMENT},
        {"-=", C_TOK_MINUS_ASSIGN},
        {"...", C_TOK_ELLIPSIS},
        {"/=", C_TOK_SLASH_ASSIGN},
        {":>", ']'},
        {"<:", '['},
        {"<%", '{'},
        {"<<=", C_TOK_SHIFT_LEFT_ASSIGN},
        {"<<", C_TOK_SHIFT_LEFT},
        {"<=", C_TOK_LESS_EQUAL},
        {"==", C_TOK_EQUAL},
        {">>=", C_TOK_SHIFT_RIGHT_ASSIGN},
        {">>", C_TOK_SHIFT_RIGHT},
        {">=", C_TOK_GREATER_EQUAL},
        {"^=", C_TOK_XOR_ASSIGN},
        {"||", C_TOK_LOGICAL_OR},
        {"|=", C_TOK_OR_ASSIGN},
    };

    static const unsigned char start[128] = {
        ['!'] = 1,  ['#'] = 2,  ['%'] = 3,  ['&'] = 7,  ['*'] = 9,
        ['+'] = 10, ['-'] = 12, ['.'] = 15, ['/'] = 16, [':'] = 17,
        ['<'] = 18, ['='] = 23, ['>'] = 24, ['^'] = 27, ['|'] = 28};
    size_t k = first < 128 ? start[first] : 0;
    if (k && i + 1 < length) {
      int matched = 0;
      for (; k < sizeof operators / sizeof *operators && operators[k].spelling[0] == ch;
           k++) {
        const char *op = operators[k].spelling;
        if (op[1] != text[i + 1]) {
          continue;
        }
        size_t n = !op[2] ? 2 : !op[3] ? 3 : 4;
        if (n == 2 || (n <= length - i && !memcmp(op + 2, text + i + 2, n - 2))) {
          t->kind = operators[k].kind;
          t->text = op;
          t->length = n;
          matched = 1;
          i += n;
          break;
        }
      }
      if (matched) {
        continue;
      }
    }
    t->kind = (unsigned char)ch;
    t->text = first < 128 && source_single_punctuation[first][0]
                  ? source_single_punctuation[first]
                  : source_text(&c->frontend->arena, text + i, 1);
    t->length = 1;
    i++;
  }
  return i;
}

size_t c99_lex_one(C99 *c, const char *path, const char *text, size_t length, size_t at,
                   CTok *token) {
  memset(token, 0, sizeof *token);
  c->tokens = token;
  c->count = 0;
  c->capacity_tokens = 1;
  return read_tokens(c, path, text, length, at, 1);
}

int (*c99_text_reader)(C99 *, const char *, const char *, size_t);

void c99_lex(C99 *c, const char *path, const char *text, size_t length) {
  const char *saved_file = c->file;
  size_t saved_line = c->line;
  c->file = path;
  c->line = 1;
  text = logical_lines(c, text, &length);
  int read = c99_text_reader ? c99_text_reader(c, path, text, length) : C99_TEXT_LEFT;
  if (read != C99_TEXT_READ) {
    /* Reserve a typical token density, capped for large comments and strings. */
    if (!c->capacity_tokens && length >= 1024) {
      size_t capacity = length > 262144 ? 65536 : length / 4;
      c->tokens = calloc(capacity, sizeof *c->tokens);
      if (!c->tokens) {
        zx_error("out of memory");
      }
      c->capacity_tokens = capacity;
    } else if (c->count < c->capacity_tokens) {
      /* A reused lexer may have rewound the token count. Keep its prefix and
         clear stale literal and macro state across the unused range. */
      memset(c->tokens + c->count, 0,
             (c->capacity_tokens - c->count) * sizeof *c->tokens);
    }
    read_tokens(c, path, text, length, 0, SIZE_MAX);
    if (read == C99_TEXT_BROKEN) {
      zx_error("%s: the GPU found an open quote or comment that is not there", path);
    }
  }
  c->file = saved_file;
  c->line = saved_line;
}

_Noreturn void c99_error(C99 *c, size_t line, const char *file, const char *format,
                         ...) {
  fprintf(stderr, "%s:%zu: ", file ? file : "<c>", line);
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
  exit(1);
  (void)c;
}
