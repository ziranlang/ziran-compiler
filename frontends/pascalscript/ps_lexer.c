#include "ps_lexer.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct SymbolName SymbolName;

struct SymbolName {
  char *name;
  SymbolName *next;
};

typedef struct {
  PsToken *tokens;
  size_t count, capacity;
  SymbolName *defines;
  const char *entry, *include_dir;
} PsLexer;
typedef struct Branch Branch;

struct Branch {
  Branch *outer;
  size_t start;
  int active, alternate;
};

typedef struct {
  PsLexer *lexer;
  Source *s;
  size_t pos;
  unsigned depth;
  Branch *branch;
} Input;

static int lower(int c) {
  return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

static int letter(int c) {
  return (lower(c) >= 'a' && lower(c) <= 'z') || c == '_';
}

static int digit(int c) {
  return c >= '0' && c <= '9';
}

static int space(int c) {
  return c == ' ' || (c >= '\t' && c <= '\r');
}

static int hex(int c) {
  if (digit(c)) {
    return c - '0';
  }
  c = lower(c);
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
}

static int peek(Input *in, size_t ahead) {
  return ahead < in->s->length - in->pos ? (unsigned char)in->s->text[in->pos + ahead]
                                         : EOF;
}

static void fold(char *p) {
  for (; *p; p++) {
    *p = (char)lower(*p);
  }
}

static int active(Branch *b) {
  return !b || b->active;
}

static PsToken *append(Input *in, int kind, size_t start) {
  PsLexer *l = in->lexer;
  if (l->count == l->capacity) {
    if (l->capacity > SIZE_MAX / 2 / sizeof(PsToken)) {
      source_error(in->s, start, "too many Pascal Script tokens");
    }
    l->capacity = l->capacity ? 2 * l->capacity : 64;
    PsToken *p = source_alloc(in->s->arena, l->capacity * sizeof *p);
    if (l->count) {
      memcpy(p, l->tokens, l->count * sizeof *p);
    }
    l->tokens = p;
  }
  PsToken *t = &l->tokens[l->count++];
  *t = (PsToken){kind, in->s, start, in->pos, in->pos - start, NULL, 0};
  return t;
}

static void scan(Input *in);

static int absolute_path(const char *name) {
  return *name == '/' || *name == '\\' || (name[0] && name[1] == ':');
}

/* Keep the actual opened path on Source, including the shared directory. */
static char *include_path(Arena *arena, const char *base, const char *dir,
                          const char *name) {
  size_t prefix = 0;
  if (!absolute_path(name) && (!dir || !absolute_path(dir))) {
    for (size_t i = 0; base[i]; i++) {
      if (base[i] == '/' || base[i] == '\\') {
        prefix = i + 1;
      }
    }
  }
  size_t n = dir ? strlen(dir) : 0;
  char *path = source_alloc(arena, prefix + n + strlen(name) + 2);
  memcpy(path, base, prefix);
  if (n) {
    memcpy(path + prefix, dir, n);
    prefix += n;
    if (dir[n - 1] != '/' && dir[n - 1] != '\\') {
      path[prefix++] = '/';
    }
  }
  strcpy(path + prefix, name);
  for (char *p = path; *p; p++) {
    if (*p == '\\') {
      *p = '/';
    }
  }
  return path;
}

static void include(Input *in, size_t at, char *name) {
  Source *s = in->s;
  if (in->depth >= 64) {
    source_error(s, at, "Pascal Script include depth exceeds 64 (possible cycle)");
  }
  size_t len = strlen(name);
  if (*name == '\'' || *name == '"') {
    if (len < 2 || name[len - 1] != *name) {
      source_error(s, at, "unterminated include path");
    }
    name[len - 1] = 0;
    name++;
  }
  if (!*name) {
    source_error(s, at, "missing include path");
  }
  const char *dir = in->lexer->include_dir;
  const char *base = dir ? in->lexer->entry : s->path;
  char *path = include_path(s->arena, base, NULL, name);
  FILE *f = fopen(path, "rb");
  if (!f && errno == ENOENT && dir && !absolute_path(name)) {
    char *shared = include_path(s->arena, base, dir, name);
    f = fopen(shared, "rb");
    if (!f) {
      source_error(s, at, "cannot open include '%s' or '%s'", path, shared);
    }
    path = shared;
  }
  if (!f) {
    source_error(s, at, "cannot open include '%s'", path);
  }
  long length;
  if (fseek(f, 0, SEEK_END) || (length = ftell(f)) < 0 ||
      (uintmax_t)length >= SIZE_MAX || fseek(f, 0, SEEK_SET)) {
    fclose(f);
    source_error(s, at, "cannot size include '%s'", path);
  }
  char *bytes = source_alloc(s->arena, (size_t)length + 1);
  size_t n = fread(bytes, 1, (size_t)length, f);
  if (fclose(f) || n != (size_t)length) {
    source_error(s, at, "cannot read include '%s'", path);
  }
  bytes[n] = 0;
  Source *part = source_alloc(s->arena, sizeof *part);
  *part = (Source){path, bytes, n, s->arena};
  Input nested = {in->lexer, part, 0, in->depth + 1, NULL};
  scan(&nested);
}

static void directive(Input *in, size_t at, size_t begin, size_t end) {
  Source *s = in->s;
  char *cmd = source_text(s->arena, s->text + begin, end - begin);
  while (space(*cmd)) {
    cmd++;
  }
  char *arg = cmd;
  while (*arg && !space(*arg)) {
    arg++;
  }
  if (*arg) {
    *arg++ = 0;
  }
  while (space(*arg)) {
    arg++;
  }
  size_t n = strlen(arg);
  while (n && space(arg[n - 1])) {
    arg[--n] = 0;
  }
  fold(cmd);
  Branch *b = in->branch;
  int condition = !strcmp(cmd, "ifdef") || !strcmp(cmd, "ifndef");
  if (!strcmp(cmd, "else") || !strcmp(cmd, "endif")) {
    if (!b || *arg) {
      source_error(s, at, "invalid $%s", cmd);
    }
    if (!strcmp(cmd, "endif")) {
      in->branch = b->outer;
    } else {
      if (b->alternate) {
        source_error(s, at, "duplicate $else");
      }
      b->alternate = 1;
      b->active = active(b->outer) && !b->active;
    }
    return;
  }
  if (!condition && !active(b)) {
    return;
  }
  if (!strcmp(cmd, "i") || !strcmp(cmd, "include")) {
    include(in, at, arg);
    return;
  }
  if (!strcmp(cmd, "event") || !strcmp(cmd, "command") || !strcmp(cmd, "cmd")) {
    PsToken *token = append(in, !strcmp(cmd, "event") ? PS_EVENT : PS_COMMAND, at);
    token->text = arg;
    token->text_length = n;
    return;
  }
  if (!condition && strcmp(cmd, "define") && strcmp(cmd, "undef")) {
    source_error(s, at, "unsupported Pascal Script directive $%s", cmd);
  }
  if (!letter(*arg)) {
    source_error(s, at, "expected symbol after $%s", cmd);
  }
  for (char *p = arg; *p; p++) {
    if (!letter(*p) && !digit(*p)) {
      source_error(s, at, "invalid directive symbol");
    }
  }
  fold(arg);
  SymbolName **slot = &in->lexer->defines;
  while (*slot && strcmp((*slot)->name, arg)) {
    slot = &(*slot)->next;
  }
  if (condition) {
    int take = !strcmp(cmd, "ifdef") ? *slot != NULL : *slot == NULL;
    in->branch = source_alloc(s->arena, sizeof *b);
    *in->branch = (Branch){b, at, active(b) && take, 0};
  } else if (!strcmp(cmd, "undef")) {
    if (*slot) {
      *slot = (*slot)->next;
    }
  } else if (!*slot) {
    *slot = source_alloc(s->arena, sizeof **slot);
    **slot = (SymbolName){arg, NULL};
  }
}

static void comment(Input *in) {
  size_t at = in->pos;
  int brace = peek(in, 0) == '{';
  in->pos += brace ? 1 : 2;
  size_t begin = in->pos;
  while (brace ? peek(in, 0) != '}' : !(peek(in, 0) == '*' && peek(in, 1) == ')')) {
    if (peek(in, 0) <= 0) {
      source_error(in->s, at, "unterminated Pascal Script comment");
    }
    in->pos++;
  }
  size_t end = in->pos;
  in->pos += brace ? 1 : 2;
  if (begin < end && in->s->text[begin] == '$') {
    directive(in, at, begin + 1, end);
  }
}

static void number(Input *in) {
  size_t start = in->pos;
  int based = peek(in, 0) == '$';
  if (based) {
    in->pos++;
    if (hex(peek(in, 0)) == 16) {
      source_error(in->s, start, "expected hexadecimal digits");
    }
    while (hex(peek(in, 0)) < 16) {
      in->pos++;
    }
  } else {
    while (digit(peek(in, 0))) {
      in->pos++;
    }
    if (peek(in, 0) == '.' && digit(peek(in, 1))) {
      in->pos++;
      while (digit(peek(in, 0))) {
        in->pos++;
      }
    }
    if (lower(peek(in, 0)) == 'e') {
      in->pos++;
      if (peek(in, 0) == '+' || peek(in, 0) == '-') {
        in->pos++;
      }
      if (!digit(peek(in, 0))) {
        source_error(in->s, start, "expected exponent digits");
      }
      while (digit(peek(in, 0))) {
        in->pos++;
      }
    }
  }
  if (letter(peek(in, 0))) {
    source_error(in->s, start, "invalid numeric literal");
  }
  PsToken *t = append(in, TOK_NUMBER, start);
  t->text = source_text(in->s->arena, in->s->text + start, t->text_length);
  if (based) {
    for (size_t i = 1; i < t->text_length; i++) {
      t->number = t->number * 16 + hex(t->text[i]);
    }
  } else {
    char *end;
    t->number = strtod(t->text, &end);
    if (*end) {
      source_error(in->s, start, "invalid decimal literal");
    }
  }
  if (!isfinite(t->number)) {
    source_error(in->s, start, "numeric literal out of range");
  }
}

static size_t encode(char *out, unsigned value) {
  if (value < 128) {
    if (out) {
      *out = (char)value;
    }
    return 1;
  }
  unsigned n = value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
  if (out) {
    for (unsigned i = n - 1; i; i--) {
      out[i] = (char)(128 | (value & 63));
      value >>= 6;
    }
    out[0] = (char)((n == 2 ? 192 : n == 3 ? 224 : 240) | value);
  }
  return n;
}

/* Count first so a file with many small literals needs only linear storage. */
static size_t string_parts(Input *in, char *out) {
  size_t used = 0;
  do {
    size_t at = in->pos++;
    if (in->s->text[at] == '#') {
      unsigned base = 10, value = 0;
      if (peek(in, 0) == '$') {
        base = 16;
        in->pos++;
      }
      if ((unsigned)hex(peek(in, 0)) >= base) {
        source_error(in->s, at, "expected character code");
      }
      while ((unsigned)hex(peek(in, 0)) < base) {
        value = value * base + hex(peek(in, 0));
        in->pos++;
        if (value > 0x10ffff) {
          source_error(in->s, at, "character code out of range");
        }
      }
      if (value >= 0xd800 && value <= 0xdfff) {
        source_error(in->s, at, "invalid Unicode scalar");
      }
      used += encode(out ? out + used : NULL, value);
    } else {
      for (;;) {
        int c = peek(in, 0);
        if (c <= 0 || c == '\n' || c == '\r') {
          source_error(in->s, at, "unterminated Pascal Script string");
        }
        in->pos++;
        if (c == '\'') {
          if (peek(in, 0) != '\'') {
            break;
          }
          in->pos++;
        }
        if (out) {
          out[used] = (char)c;
        }
        used++;
      }
    }
  } while (peek(in, 0) == '\'' || peek(in, 0) == '#');
  return used;
}

static void scan(Input *in) {
  Source *s = in->s;
  if (s->length >= 3 && !memcmp(s->text, "\xef\xbb\xbf", 3)) {
    in->pos = 3;
  }
  while (in->pos < s->length) {
    size_t at = in->pos;
    int c = peek(in, 0), next = peek(in, 1);
    if (space(c)) {
      in->pos++;
      continue;
    }
    if (c == '/' && next == '/') {
      while (peek(in, 0) != EOF && peek(in, 0) != '\n' && peek(in, 0) != '\r') {
        in->pos++;
      }
      continue;
    }
    if (c == '{' || (c == '(' && next == '*')) {
      comment(in);
      continue;
    }
    if (!active(in->branch)) {
      in->pos++;
      if (c == '\'') {
        while (peek(in, 0) != EOF && peek(in, 0) != '\n' && peek(in, 0) != '\r' &&
               peek(in, 0) != '\'') {
          in->pos++;
        }
        if (peek(in, 0) == '\'') {
          in->pos++;
        }
      }
      continue;
    }
    if (c == '\'' || c == '#') {
      size_t n = string_parts(in, NULL);
      char *out = source_alloc(s->arena, n + 1);
      in->pos = at;
      string_parts(in, out);
      out[n] = 0;
      PsToken *t = append(in, TOK_STRING, at);
      t->text = out;
      t->text_length = n;
      continue;
    }
    if (digit(c) || c == '$') {
      number(in);
      continue;
    }
    int kind = TOK_OPERATOR;
    if (letter(c)) {
      kind = TOK_NAME;
      do {
        in->pos++;
      } while (letter(peek(in, 0)) || digit(peek(in, 0)));
    } else {
      if (!c || !strchr("+-*/=<>:;,.()[]@^", c)) {
        source_error(s, at, "unexpected Pascal Script byte 0x%02x", (unsigned)c);
      }
      in->pos++;
      if ((next == '=' && (c == ':' || c == '<' || c == '>')) ||
          (c == '<' && next == '>') || (c == '.' && next == '.')) {
        in->pos++;
      }
    }
    PsToken *t = append(in, kind, at);
    char *text = source_text(s->arena, s->text + at, t->text_length);
    if (kind == TOK_NAME) {
      fold(text);
    }
    t->text = text;
  }
  if (in->branch) {
    source_error(s, in->branch->start, "missing $endif");
  }
}

PsToken *ps_lex(Source *source, size_t *count) {
  const char *dir = getenv("ZIRAN_PS_INCLUDE");
  PsLexer lexer = {.entry = source->path, .include_dir = dir && *dir ? dir : NULL};
  Input root = {&lexer, source, 0, 0, NULL};
  scan(&root);
  *count = lexer.count;
  append(&root, TOK_END, source->length)->text = "";
  return lexer.tokens;
}
