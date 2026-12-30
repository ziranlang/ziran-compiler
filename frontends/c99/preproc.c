#include "c99.h"
#include "../../driver/packages/packages.h"
#include "../../core/profile.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The preprocessor runs translation phases 1-4 over the shared token array:
 * directives, conditional inclusion and macro expansion. Included files are
 * lexed and spliced into the same stream, so directives and macros nest
 * naturally. Output becomes the parser's token stream. */

struct CHide {
  const char *name;
  CHide *next;
};

typedef struct CMacro CMacro;

struct CMacro {
  const char *name;
  uint64_t hash;
  int is_function;
  int variadic;
  int joins; /* It has a ##. */
  const char **params;
  size_t param_count;
  CTok *body;
  size_t body_count;
  CMacro *next;
};

typedef struct CSaved CSaved;

struct CSaved {
  const char *name;
  int is_macro; /* or it was none */
  CMacro macro;
  CSaved *next;
};

typedef struct {
  uint64_t lookups, probes;
  CMacro **buckets;
  size_t capacity, count;
  int measured;
  int keywords; /* A word of C is the name of a macro, such as inline. */
  uint32_t prefixes[256][2];
} CMacros;

typedef struct {
  Arena *scratch;
  CSaved *saved; /* by #pragma push_macro */
  CMacros *macros;
  CTok *out;
  size_t out_count, out_capacity;
  int depth;
  int final_output;
  C99 *parser;
  int joined;
  /* A macro's name that ended a replacement. Its arguments may follow that. */
  CTok waiting;
  int waits;
  int blank; /* A macro behind a blank expanded to nothing. */
} CPreproc;

static void append_tokens(CTok **out, size_t *capacity, size_t used, const CTok *tokens,
                          size_t count) {
  if (!count) {
    return;
  }
  if (count > SIZE_MAX / sizeof **out - used) {
    zx_error("too many preprocessor tokens");
  }
  if (used + count > *capacity) {
    size_t next = *capacity ? *capacity * 2 : 256;
    if (next < used + count || next > SIZE_MAX / sizeof **out) {
      next = used + count;
    }
    *out = realloc(*out, next * sizeof **out);
    if (!*out) {
      zx_error("out of memory");
    }
    *capacity = next;
  }
  memcpy(*out + used, tokens, count * sizeof **out);
}

static void reserve_input(CPreproc *p, size_t count) {
  C99 *c = p->parser;
  if (count > SIZE_MAX / sizeof *c->input - p->out_count) {
    zx_error("too many preprocessor tokens");
  }
  size_t need = p->out_count + count;
  if (need > p->out_capacity) {
    size_t next = p->out_capacity ? p->out_capacity * 2 : 256;
    if (next < need || next > SIZE_MAX / sizeof *c->input) {
      next = need;
    }
    c->input = realloc(c->input, next * sizeof *c->input);
    if (!c->input) {
      zx_error("out of memory");
    }
    p->out_capacity = next;
  }
}

static void emit_run(CPreproc *p, const CTok *tokens, size_t count) {
  if (!count) {
    return;
  }
  if (!p->parser) {
    /* Argument rescans and #if evaluation need writable token records. */
    append_tokens(&p->out, &p->out_capacity, p->out_count, tokens, count);
    p->out[p->out_count].blank |= p->blank;
    p->blank = 0;
  } else {
    C99 *c = p->parser;
    reserve_input(p, count);
    /* Raw files outlive parsing. Macro replacements and disjoint spans
     * joined across include returns instead belong to temporary buffers. */
    if (p->depth || p->joined) {
      CTok *copy = source_alloc(&c->replacements, count * sizeof *copy);
      memcpy(copy, tokens, count * sizeof *copy);
      for (size_t k = 0; k < count; k++) {
        copy[k].hideset = NULL;
      }
      tokens = copy;
    }
    for (size_t k = 0; k < count; k++) {
      c->input[p->out_count + k] = tokens + k;
    }
  }
  p->out_count += count;
}

static uint64_t macro_hash(const char *name) {
  uint64_t hash = UINT64_C(14695981039346656037);
  for (const unsigned char *at = (const unsigned char *)name; *at; at++) {
    hash = (hash ^ *at) * UINT64_C(1099511628211);
  }
  return hash;
}

/* One bit per low six bits of the second byte, including the terminator
 * for a single-character name. Use word-sized shifts on portable targets. */
static int macro_prefix(const CMacros *table, const char *name) {
  unsigned second = (unsigned char)name[1] & 63;
  return (table->prefixes[(unsigned char)name[0]][second >> 5] >> (second & 31)) & 1;
}

/* At preprocessing time keywords are still identifiers. In particular,
 * PCRE2 uses default as the third parameter of TABLE_GET. */
static int parameter_token(int kind) {
  return kind == C_TOK_NAME || (kind >= C_KW_AUTO && kind <= C_KW_VALUE);
}

static int may_name_macro(const CMacros *table, int kind) {
  return kind == C_TOK_NAME || (table->keywords && parameter_token(kind));
}

static CMacro *macro_find(CPreproc *p, const char *name) {
  CMacros *table = p->macros;
  if (table->measured) {
    table->lookups++;
  }
  if (!macro_prefix(table, name)) {
    return NULL;
  }
  uint64_t hash = macro_hash(name);
  for (CMacro *m = table->buckets[hash & (table->capacity - 1)]; m; m = m->next) {
    if (table->measured) {
      table->probes++;
    }
    if (m->hash == hash && !strcmp(m->name, name)) {
      return m;
    }
  }
  return NULL;
}

static void macro_insert(CPreproc *p, CMacro *m) {
  CMacros *table = p->macros;
  if (table->count >= table->capacity * 3 / 4) {
    size_t capacity = table->capacity ? table->capacity * 2 : 64;
    CMacro **buckets = source_alloc(p->scratch, capacity * sizeof *buckets);
    for (size_t i = 0; i < table->capacity; i++) {
      CMacro *current = table->buckets[i];
      while (current) {
        CMacro *next = current->next;
        size_t slot = current->hash & (capacity - 1);
        current->next = buckets[slot];
        buckets[slot] = current;
        current = next;
      }
    }
    table->buckets = buckets;
    table->capacity = capacity;
  }
  size_t slot = m->hash & (table->capacity - 1);
  m->next = table->buckets[slot];
  table->buckets[slot] = m;
  /* Undef may leave a false positive. A negative skips hashing the whole name. */
  unsigned second = (unsigned char)m->name[1] & 63;
  table->prefixes[(unsigned char)m->name[0]][second >> 5] |= 1u << (second & 31);
  table->count++;
}

static void macro_remove(CPreproc *p, const char *name) {
  CMacros *table = p->macros;
  if (!table->capacity) {
    return;
  }
  uint64_t hash = macro_hash(name);
  CMacro **link = &table->buckets[hash & (table->capacity - 1)];
  while (*link) {
    if ((*link)->hash == hash && !strcmp((*link)->name, name)) {
      *link = (*link)->next;
      table->count--;
      return;
    }
    link = &(*link)->next;
  }
}

static int hidden(const CTok *t, const char *name) {
  for (CHide *h = t->hideset; h; h = h->next) {
    if (!strcmp(h->name, name)) {
      return 1;
    }
  }
  return 0;
}

static CHide *hide_with(CPreproc *p, CHide *set, const char *name) {
  CHide *h = source_alloc(p->scratch, sizeof *h);
  h->name = name;
  h->next = set;
  return h;
}

static CHide *hide_union(CPreproc *p, CHide *a, CHide *b) {
  if (!a || a == b) {
    return b;
  }
  CHide *out = a;
  for (; b; b = b->next) {
    int found = 0;
    for (CHide *h = a; h; h = h->next) {
      if (!strcmp(h->name, b->name)) {
        found = 1;
        break;
      }
    }
    if (!found) {
      out = hide_with(p, out, b->name);
    }
  }
  return out;
}

/* The names that A and B both hide. */
static CHide *hide_common(CPreproc *p, CHide *a, CHide *b) {
  if (a == b) {
    return a;
  }
  CHide *out = NULL;
  for (; b && a; a = a->next) {
    if (hidden(&(CTok){.hideset = b}, a->name)) {
      out = hide_with(p, out, a->name);
    }
  }
  return out;
}

static void expand_stream(C99 *c, CPreproc *p, CTok *tokens, size_t count);

static void define_macro(C99 *c, CPreproc *p, size_t *at, size_t end) {
  CTok *tokens = c->tokens;
  size_t i = *at;
  if (i >= end || !parameter_token(tokens[i].kind)) {
    c99_error(c, tokens[i].line, tokens[i].file, "#define needs a name");
  }
  p->macros->keywords |= tokens[i].kind != C_TOK_NAME;
  if (c->linux_c && !strcmp(tokens[i].text, "__attribute__")) {
    /* The C library removes attributes for compilers other than GCC, also those that
     * change the layout of its structs. */
    return;
  }
  CMacro *m = source_alloc(p->scratch, sizeof *m);
  const char *rest = NULL; /* GNU's name for __VA_ARGS__ */
  m->name = tokens[i].text;
  m->hash = macro_hash(m->name);
  i++;
  if (i < end && tokens[i].kind == '(' && tokens[i].line == tokens[*at].line &&
      tokens[i].column == tokens[*at].column + strlen(tokens[*at].text)) {
    /* Function-like only when '(' immediately follows the name. */
    m->is_function = 1;
    i++;
    size_t close = i;
    while (close < end && tokens[close].kind != ')') {
      close++;
    }
    m->params = source_alloc(p->scratch, (close - i) * sizeof *m->params);
    if (i < end && tokens[i].kind == ')') {
      i++;
    } else {
      while (i < end) {
        if (tokens[i].kind == C_TOK_ELLIPSIS) {
          m->variadic = 1;
          i++;
        } else if (!parameter_token(tokens[i].kind)) {
          c99_error(c, tokens[i].line, tokens[i].file,
                    "macro parameters must be names");
        } else if (i + 1 < end && tokens[i + 1].kind == C_TOK_ELLIPSIS) {
          m->variadic = 1;
          rest = tokens[i].text;
          i += 2;
        } else {
          m->params[m->param_count++] = tokens[i].text;
          i++;
        }
        if (i < end && tokens[i].kind == ',') {
          i++;
          continue;
        }
        if (i < end && tokens[i].kind == ')') {
          i++;
          break;
        }
        c99_error(c, tokens[i].line, tokens[i].file, "bad macro parameter list");
      }
    }
  }
  m->body_count = end - i;
  if (m->body_count) {
    size_t bytes = m->body_count * sizeof *m->body;
    m->body = memcpy(source_alloc(p->scratch, bytes), tokens + i, bytes);
    for (size_t k = 0; rest && k < m->body_count; k++) {
      if (parameter_token(m->body[k].kind) && !strcmp(m->body[k].text, rest)) {
        m->body[k].kind = C_TOK_NAME;
        m->body[k].text = "__VA_ARGS__";
        m->body[k].length = strlen("__VA_ARGS__");
      }
    }
  }
  for (size_t k = 0; k < m->body_count; k++) {
    if (m->body[k].kind == C_TOK_HASH_HASH) {
      m->joins = 1;
      if (!k || k + 1 == m->body_count) {
        c99_error(c, tokens[*at].line, tokens[*at].file, "## in %s has only one side",
                  m->name);
      }
    }
  }
  i = end;
  CMacro *existing = macro_find(p, m->name);
  if (existing) {
    if (existing->body_count && !existing->body->file) {
      c99_error(c, tokens[*at].line, tokens[*at].file,
                "cannot redefine predefined macro %s", m->name);
    }
    m->next = existing->next;
    *existing = *m;
  } else {
    macro_insert(p, m);
  }
  *at = i;
}

/* #pragma push_macro("NAME") and pop_macro("NAME") */
static void save_macro(CPreproc *p, const CTok *text, int push) {
  const char *name = source_text(p->scratch, text->text, text->length);
  CMacro *m = macro_find(p, name);
  if (push) {
    CSaved *saved = source_alloc(p->scratch, sizeof *saved);
    *saved = (CSaved){.name = name, .is_macro = m != NULL, .next = p->saved};
    if (m) {
      saved->macro = *m;
    }
    p->saved = saved;
    return;
  }
  for (CSaved **at = &p->saved; *at; at = &(*at)->next) {
    CSaved *saved = *at;
    if (!strcmp(saved->name, name)) {
      *at = saved->next;
      macro_remove(p, name);
      if (saved->is_macro) {
        macro_insert(p, &saved->macro);
      }
      return;
    }
  }
}

/* Give every translation unit its own command-line macro state. Lex each
 * replacement separately so a directive cannot consume tokens from the file. */
static void command_defines(C99 *c, CPreproc *p) {
  C99 option = {.frontend = c->frontend, .module = c->module, .linux_c = c->linux_c};
  for (const char *const *arg = c->frontend->c_defines; *arg; arg++) {
    if (!strcmp(*arg, "-I") || !strcmp(*arg, "-include")) {
      if (!arg[1]) {
        zx_error("missing argument for %s", *arg);
      }
      arg++;
      continue;
    }
    if (c->linux_c && !strcmp(*arg, "-U")) {
      if (!arg[1]) {
        zx_error("missing argument for %s", *arg);
      }
      macro_remove(p, *++arg);
      continue;
    }
    const char *equal = strchr(*arg, '=');
    size_t length = equal ? (size_t)(equal - *arg) : strlen(*arg);
    if (!length || strpbrk(*arg, "\r\n")) {
      zx_error("expected -DNAME or -DNAME=VALUE");
    }
    const char *value = equal ? equal + 1 : "1";
    char *line = source_alloc(p->scratch, length + strlen(value) + 2);
    memcpy(line, *arg, length);
    line[length] = ' ';
    strcpy(line + length + 1, value);
    option.count = 0;
    c99_lex(&option, "<command line>", line, strlen(line));
    if (!option.count || !parameter_token(option.tokens[0].kind) ||
        option.tokens[0].length != length) {
      zx_error("invalid C macro name in -D%s", *arg);
    }
    size_t at = 0;
    define_macro(&option, p, &at, option.count);
  }
  free(option.tokens);
}

/* Evaluates a #if/#elif expression with C integer rules after expansion. */
typedef struct {
  CTok *tokens;
  size_t count, at;
  C99 *c;
  size_t line;
  const char *file;
} CEval;

static long long eval_choice(CEval *e, int *is_unsigned);

static void eval_expect(CEval *e, int kind) {
  if (e->at >= e->count || e->tokens[e->at].kind != kind) {
    c99_error(e->c, e->line, e->file, "bad #if expression");
  }
  e->at++;
}

static long long eval_unary(CEval *e, int *is_unsigned) {
  if (e->at >= e->count) {
    c99_error(e->c, e->line, e->file, "bad #if expression");
  }
  CTok *t = &e->tokens[e->at];
  if (t->kind == '(') {
    e->at++;
    long long value = eval_choice(e, is_unsigned);
    eval_expect(e, ')');
    return value;
  }
  if (t->kind == '-') {
    e->at++;
    int inner_unsigned = 0;
    long long value = eval_unary(e, &inner_unsigned);
    if (inner_unsigned) {
      *is_unsigned = 1;
      return (long long)(0ULL - (unsigned long long)value);
    }
    return -value;
  }
  if (t->kind == '+') {
    e->at++;
    return eval_unary(e, is_unsigned);
  }
  if (t->kind == '!') {
    e->at++;
    int inner = 0;
    long long value = eval_unary(e, &inner);
    return !value;
  }
  if (t->kind == '~') {
    e->at++;
    int inner = 0;
    long long value = eval_unary(e, &inner);
    if (inner) {
      *is_unsigned = 1;
      return (long long)~(unsigned long long)value;
    }
    return ~value;
  }
  if (t->kind == C_TOK_INT || t->kind == C_TOK_CHAR) {
    e->at++;
    /* In #if, all integer types have the width of intmax_t or uintmax_t. */
    *is_unsigned = t->kind == C_TOK_INT && (t->value.integer > INT64_MAX ||
                                            (t->text && strpbrk(t->text, "uU")));
    if (e->c->linux_c && t->kind == C_TOK_CHAR && t->literal_kind == C_CHAR) {
      return (signed char)c99_token_integer(t);
    }
    return (long long)c99_token_integer(t);
  }
  if (parameter_token(t->kind)) {
    e->at++;
    return 0; /* unknown identifiers are 0 in #if */
  }
  c99_error(e->c, e->line, e->file, "bad #if expression");
}

static int eval_precedence(int kind) {
  switch (kind) {
  case '*':
  case '/':
  case '%':
    return 10;
  case '+':
  case '-':
    return 9;
  case C_TOK_SHIFT_LEFT:
  case C_TOK_SHIFT_RIGHT:
    return 8;
  case '<':
  case '>':
  case C_TOK_LESS_EQUAL:
  case C_TOK_GREATER_EQUAL:
    return 7;
  case C_TOK_EQUAL:
  case C_TOK_NOT_EQUAL:
    return 6;
  case '&':
    return 5;
  case '^':
    return 4;
  case '|':
    return 3;
  case C_TOK_LOGICAL_AND:
    return 2;
  case C_TOK_LOGICAL_OR:
    return 1;
  default:
    return 0;
  }
}

static long long eval_binary(CEval *e, int min_precedence, int *is_unsigned) {
  int left_unsigned = 0;
  long long left = eval_unary(e, &left_unsigned);
  while (e->at < e->count) {
    int kind = e->tokens[e->at].kind;
    int precedence = eval_precedence(kind);
    if (!precedence || precedence < min_precedence) {
      break;
    }
    e->at++;
    if (kind == C_TOK_LOGICAL_AND) {
      int right_unsigned = 0;
      long long right = eval_binary(e, precedence + 1, &right_unsigned);
      left = left && right;
      left_unsigned = 0;
      continue;
    }
    if (kind == C_TOK_LOGICAL_OR) {
      int right_unsigned = 0;
      long long right = eval_binary(e, precedence + 1, &right_unsigned);
      left = left || right;
      left_unsigned = 0;
      continue;
    }
    int right_unsigned = 0;
    long long right = eval_binary(e, precedence + 1, &right_unsigned);
    int unsigned_result = left_unsigned || right_unsigned;
    long long result = 0;
    switch (kind) {
    case '*':
      result = unsigned_result
                   ? (long long)((unsigned long long)left * (unsigned long long)right)
                   : left * right;
      break;
    case '/':
      if (!right) {
        c99_error(e->c, e->line, e->file, "division by zero in #if");
      }
      result = unsigned_result
                   ? (long long)((unsigned long long)left / (unsigned long long)right)
                   : left / right;
      break;
    case '%':
      if (!right) {
        c99_error(e->c, e->line, e->file, "division by zero in #if");
      }
      result = unsigned_result
                   ? (long long)((unsigned long long)left % (unsigned long long)right)
                   : left % right;
      break;
    case '+':
      result = unsigned_result
                   ? (long long)((unsigned long long)left + (unsigned long long)right)
                   : left + right;
      break;
    case '-':
      result = unsigned_result
                   ? (long long)((unsigned long long)left - (unsigned long long)right)
                   : left - right;
      break;
    case C_TOK_SHIFT_LEFT:
      result = unsigned_result ? (long long)((unsigned long long)left << right)
                               : left << right;
      break;
    case C_TOK_SHIFT_RIGHT:
      result = unsigned_result ? (long long)((unsigned long long)left >> right)
                               : left >> right;
      break;
    case '<':
      result = unsigned_result ? (unsigned long long)left < (unsigned long long)right
                               : left < right;
      left_unsigned = 0;
      break;
    case '>':
      result = unsigned_result ? (unsigned long long)left > (unsigned long long)right
                               : left > right;
      left_unsigned = 0;
      break;
    case C_TOK_LESS_EQUAL:
      result = unsigned_result ? (unsigned long long)left <= (unsigned long long)right
                               : left <= right;
      left_unsigned = 0;
      break;
    case C_TOK_GREATER_EQUAL:
      result = unsigned_result ? (unsigned long long)left >= (unsigned long long)right
                               : left >= right;
      left_unsigned = 0;
      break;
    case C_TOK_EQUAL:
      result = left == right;
      left_unsigned = 0;
      break;
    case C_TOK_NOT_EQUAL:
      result = left != right;
      left_unsigned = 0;
      break;
    case '&':
      result = unsigned_result
                   ? (long long)((unsigned long long)left & (unsigned long long)right)
                   : left & right;
      break;
    case '^':
      result = unsigned_result
                   ? (long long)((unsigned long long)left ^ (unsigned long long)right)
                   : left ^ right;
      break;
    case '|':
      result = unsigned_result
                   ? (long long)((unsigned long long)left | (unsigned long long)right)
                   : left | right;
      break;
    default:
      c99_error(e->c, e->line, e->file, "bad #if expression");
    }
    left = result;
    left_unsigned = unsigned_result;
  }
  *is_unsigned = left_unsigned;
  return left;
}

/* A whole expression, with `? :`. */
static long long eval_choice(CEval *e, int *is_unsigned) {
  long long value = eval_binary(e, 0, is_unsigned);
  if (e->at < e->count && e->tokens[e->at].kind == '?') {
    int yes_unsigned = 0, no_unsigned = 0;
    e->at++;
    long long yes = eval_choice(e, &yes_unsigned);
    eval_expect(e, ':');
    long long no = eval_choice(e, &no_unsigned);
    *is_unsigned = yes_unsigned || no_unsigned;
    value = value ? yes : no;
  }
  return value;
}

static long long eval_condition(C99 *c, CTok *tokens, size_t count, size_t line,
                                const char *file) {
  CEval e = {tokens, count, 0, c, line, file};
  int unused = 0;
  return eval_choice(&e, &unused);
}

/* Expands `defined X` / `defined(X)` on one directive line, then macro-expands
 * the remaining tokens for evaluation. */
static long long linux_question(C99 *c, CTok *tokens, size_t *at, size_t end);

static long long condition_value(C99 *c, CPreproc *p, size_t start, size_t end) {
  CTok *tokens = c->tokens;
  CTok *work = malloc((end - start + 4) * sizeof *work);
  if (!work) {
    zx_error("out of memory");
  }
  size_t count = 0;
  for (size_t i = start; i < end; i++) {
    CTok t = tokens[i];
    if (t.kind == C_TOK_NAME && !strcmp(t.text, "defined")) {
      i++;
      int parenthesized = 0;
      if (i < end && tokens[i].kind == '(') {
        parenthesized = 1;
        i++;
      }
      if (i >= end || !parameter_token(tokens[i].kind)) {
        c99_error(c, t.line, t.file, "defined needs a name");
      }
      memset(&t, 0, sizeof t);
      t.kind = C_TOK_INT;
      t.literal_kind = C_INT;
      t.value.integer = macro_find(p, tokens[i].text) ? 1 : 0;
      t.line = tokens[i].line;
      t.file = tokens[i].file;
      i++;
      if (parenthesized) {
        if (i >= end || tokens[i].kind != ')') {
          c99_error(c, t.line, t.file, "missing ) after defined(");
        }
        i++;
      }
      work[count++] = t;
      i--; /* compensate the loop increment */
      continue;
    }
    if (c->linux_c && t.kind == C_TOK_NAME && !strncmp(t.text, "__has_", 6)) {
      CTok answer = {.kind = C_TOK_INT,
                     .literal_kind = C_INT,
                     .line = t.line,
                     .file = t.file,
                     .text = "0"};
      answer.value.integer = (unsigned long long)linux_question(c, tokens, &i, end);
      work[count++] = answer;
      continue;
    }
    work[count++] = t;
  }
  CPreproc sub = {.scratch = p->scratch, .macros = p->macros};
  sub.final_output = 1;
  expand_stream(c, &sub, work, count);
  long long value = sub.out_count
                        ? eval_condition(c, sub.out, sub.out_count,
                                         c->tokens[start].line, c->tokens[start].file)
                        : 0;
  free(sub.out);
  free(work);
  return value;
}

static const CQuoted *source_literal(const CTok *t) {
  return t->kind == C_TOK_CHAR || t->kind == C_TOK_STRING ? t->value.quoted : NULL;
}

/* Expands one function-like macro invocation with substituted arguments. */
/* Writes the source text of T to OUT unless that is NULL. Returns its length. */
static size_t token_spelling(const CTok *t, char *out) {
  const CQuoted *quoted = source_literal(t);
  const char *text = quoted ? quoted->spelling : t->text;
  size_t length = quoted ? quoted->length : t->length;
  if (quoted || t->kind != C_TOK_STRING) {
    if (out) {
      memcpy(out, text, length);
    }
    return length;
  }
  /* A string that # or __FILE__ made and no file spells. */
  char *start = out;
  size_t total = length + 2;
  for (size_t k = 0; k < length; k++) {
    total += text[k] == '"' || text[k] == '\\';
  }
  if (out) {
    *out++ = '"';
    for (size_t k = 0; k < length; k++) {
      if (text[k] == '"' || text[k] == '\\') {
        *out++ = '\\';
      }
      *out++ = text[k];
    }
    start[total - 1] = '"';
  }
  return total;
}

/* What the operator ## makes of two tokens. */
static CTok join_tokens(C99 *c, CPreproc *p, const CTok *left, const CTok *right) {
  size_t first = token_spelling(left, NULL);
  size_t length = first + token_spelling(right, NULL), end = 0;
  char *text = source_alloc(&c->frontend->arena, length + 1);
  token_spelling(left, text);
  token_spelling(right, text + first);
  text[length] = 0;
  CTok joined = {.text = text, .length = length};
  if (*text == '.' ? length > 1 && isdigit((unsigned char)text[1])
                   : isdigit((unsigned char)*text)) {
    /* More than a number can be, such as 1_a, is one word until it is used. */
    while (end < length &&
           (isalnum((unsigned char)text[end]) || text[end] == '_' || text[end] == '.' ||
            (strchr("+-", text[end]) && strchr("eEpP", text[end - 1])))) {
      end++;
    }
    if (!c99_number_token(&joined)) {
      joined.kind = C_TOK_PP_NUMBER;
    }
  } else {
    C99 reader = {.frontend = c->frontend, .linux_c = c->linux_c, .line = left->line};
    end = c99_lex_one(&reader, left->file, text, length, 0, &joined);
    end = reader.count ? end : 0;
  }
  if (end != length) {
    c99_error(c, left->line, left->file, "## cannot make one token of %.*s and %s",
              (int)first, text, text + first);
  }
  joined.line = left->line;
  joined.file = left->file;
  joined.hideset = hide_common(p, left->hideset, right->hideset);
  joined.blank = left->blank;
  return joined;
}

/* What the operator # makes of COUNT tokens. */
static CTok stringify(C99 *c, const CTok *tokens, size_t count) {
  size_t total = 0;
  for (size_t k = 0; k < count; k++) {
    total += (k && tokens[k].blank) + token_spelling(&tokens[k], NULL);
  }
  char *text = source_alloc(&c->frontend->arena, total + 1);
  size_t used = 0;
  for (size_t k = 0; k < count; k++) {
    if (k && tokens[k].blank) {
      text[used++] = ' ';
    }
    used += token_spelling(&tokens[k], text + used);
  }
  text[used] = 0;
  return (CTok){.kind = C_TOK_STRING, .text = text, .length = used};
}

static void emit_waiting(CPreproc *p) {
  if (p->waits) {
    p->waits = 0;
    p->depth++; /* The next name takes this one's place, so what is kept is a copy. */
    emit_run(p, &p->waiting, 1);
    p->depth--;
  }
}

typedef struct {
  CTok *raw, *tokens;
  size_t raw_count, count;
  int ready;
} CArgument;

static const CTok *expanded_argument(C99 *c, CPreproc *p, CArgument *arg,
                                     size_t *count) {
  if (!arg->ready) {
    CPreproc sub = {.scratch = p->scratch, .macros = p->macros, .depth = p->depth + 1};
    expand_stream(c, &sub, arg->raw, arg->raw_count);
    emit_waiting(&sub);
    arg->tokens = sub.out;
    arg->count = sub.out_count;
    arg->ready = 1;
  }
  *count = arg->count;
  return arg->tokens;
}

/* The number of the parameter that T names, or -1. __VA_ARGS__ comes after the others.
 */
static long parameter_of(const CMacro *m, const CTok *t) {
  if (!parameter_token(t->kind)) {
    return -1;
  }
  for (size_t k = 0; k < m->param_count; k++) {
    if (!strcmp(m->params[k], t->text)) {
      return (long)k;
    }
  }
  return m->variadic && !strcmp(t->text, "__VA_ARGS__") ? (long)m->param_count : -1;
}

/* Expands M where NAME stands. The new tokens hide the names in HIDESET. */
static void invoke_macro(C99 *c, CPreproc *p, CMacro *m, const CTok *name,
                         CArgument *args, size_t argc, CHide *hideset) {
  CArgument nothing = {.raw = m->body};
  const size_t rest = m->param_count;
  if (argc > rest + 1) {
    /* __VA_ARGS__ is one argument. Its commas stand between its parts in the input. */
    const CArgument *last = &args[argc - 1];
    args[rest].raw_count = (size_t)(last->raw - args[rest].raw) + last->raw_count;
    argc = rest + 1;
  }
  size_t count = 0, capacity = m->body_count + 64;
  CTok *result = malloc(capacity * sizeof *result);
  if (!result) {
    zx_error("out of memory");
  }
  int joins = 0; /* This piece of the body comes after ##, */
  int left = 0;  /* which has something on its left. */
  int blank = 0; /* A blank stands before what comes next. */
  for (size_t i = 0; i < m->body_count; i++) {
    CTok t = m->body[i];
    int first = !i;
    long slot = -1;
    if (t.kind == '#' && m->is_function && i + 1 < m->body_count &&
        (slot = parameter_of(m, &m->body[i + 1])) >= 0) {
      const CArgument *arg = (size_t)slot < argc ? &args[slot] : &nothing;
      t = stringify(c, arg->raw, arg->raw_count);
      t.blank = m->body[i++].blank;
      slot = -1;
    } else {
      slot = parameter_of(m, &t);
    }
    t.line = name->line; /* Errors name the use, not the definition. */
    t.file = name->file;
    t.hideset = hideset;
    int joined = i + 1 < m->body_count && m->body[i + 1].kind == C_TOK_HASH_HASH;
    const CTok *from = &t;
    size_t length = 1, start = count;
    if (slot >= 0) {
      CArgument *arg = (size_t)slot < argc ? &args[slot] : &nothing;
      from = arg->raw;
      length = arg->raw_count;
      if (!joins && !joined) {
        from = expanded_argument(c, p, arg, &length);
      }
    }
    append_tokens(&result, &capacity, count, from, length);
    count += length;
    if (slot >= 0 && length) {
      for (size_t k = start; k < count; k++) {
        result[k].hideset = hide_union(p, result[k].hideset, hideset);
      }
    }
    if (!joins) {
      blank |= first ? name->blank : t.blank;
    }
    if (length && !(joins && left)) {
      result[start].blank = (unsigned char)blank;
      blank = 0;
    }
    if (joins && left) {
      if (m->variadic && slot == (long)rest && result[start - 1].kind == ',') {
        /* GNU's way to leave out the comma before arguments that are not there. */
        count -= !length && (argc <= rest || !rest);
      } else if (length) {
        /* Only the neighbours of ## become one. An argument can have more tokens, such
         * as the [] in PCRE2's PRIV(callout_end_delims[]). */
        result[start - 1] = join_tokens(c, p, &result[start - 1], &result[start]);
        memmove(result + start, result + start + 1, (length - 1) * sizeof *result);
        count--;
      }
    }
    left = length || (joins && left);
    joins = joined;
    i += (size_t)joined;
  }
  /* Splice the expansion back into the stream at the name position. */
  /* c->tokens holds the scan source; the caller manages indices. */
  p->depth++;
  expand_stream(c, p, result, count);
  p->depth--;
  p->blank |= blank && !p->waits;
  free(result);
  for (size_t k = 0; k < argc; k++) {
    free(args[k].tokens);
  }
}

/* Declared-type annotations: the macros expand empty for a plain C build,
   so the preprocessor records where each expanded instead — the parser
   attaches the marker to the declaration on that line. */
static int annotation_name(const char *text) {
  return !strcmp(text, "ZX_PARAMETER") || !strcmp(text, "ZX_TUPLE") ||
         !strcmp(text, "ZX_OVERLOAD") || !strcmp(text, "ZX_OPTIONAL") ||
         !strcmp(text, "ZX_ARRAY") || !strcmp(text, "ZX_PROMISE") ||
         !strcmp(text, "ZX_STRING_INDEX") || !strcmp(text, "ZX_NUMBER_INDEX") ||
         !strcmp(text, "ZX_UNDEFINED") || !strcmp(text, "ZX_NULL") ||
         !strcmp(text, "ZX_VOID") || !strcmp(text, "ZX_ANY") ||
         !strcmp(text, "ZX_UNKNOWN") || !strcmp(text, "ZX_READONLY") ||
         !strcmp(text, "ZX_STRING") || !strcmp(text, "ZX_NUMBER") ||
         !strcmp(text, "ZX_BOOLEAN") || !strcmp(text, "ZX_BYTES") ||
         !strcmp(text, "ZX_TRUE") || !strcmp(text, "ZX_FALSE");
}

/* The marker lives as long as the declarations that read it. */
static CAnnotation *add_annotation(C99 *c, const CTok *t) {
  CAnnotation *a = source_alloc(&c->frontend->arena, sizeof *a);
  *a = (CAnnotation){.name = t->text, .line = t->line};
  CAnnotation **last = &c->annotations;
  while (*last) {
    last = &(*last)->next;
  }
  return *last = a;
}

static void linux_pragma_text(C99 *c, CPreproc *p, const CTok *text);

/* Expands macro M, named by T, with the arguments from tokens[i] on. Returns the index
 * behind them. */

static size_t call_macro(C99 *c, CPreproc *p, CMacro *m, const CTok *t, CTok *tokens,
                         size_t count, size_t i) {
  /* The input stays live through the recursive rescan. Borrow its
   * argument spans and allocate only the expanded replacements. */
  CArgument small[4], *args = small;
  size_t capacity = 4, argc = 0;
  size_t begin = i, depth = 1;
  for (;;) {
    if (i == count) {
      c99_error(c, t->line, t->file, "unterminated invocation of macro %s", m->name);
    }
    int kind = tokens[i].kind;
    if (kind == '(') {
      depth++;
    } else if (kind == ')') {
      depth--;
    }
    if (!depth || (kind == ',' && depth == 1)) {
      if (argc == capacity) {
        if (capacity > SIZE_MAX / sizeof *args / 2) {
          zx_error("too many macro arguments");
        }
        capacity *= 2;
        int local = args == small;
        CArgument *next = realloc(local ? NULL : args, capacity * sizeof *args);
        if (!next) {
          zx_error("out of memory");
        }
        if (local) {
          memcpy(next, small, sizeof small);
        }
        args = next;
      }
      args[argc++] = (CArgument){.raw = tokens + begin, .raw_count = i - begin};
      begin = i + 1;
    }
    i++;
    if (!depth) {
      break;
    }
  }
  if (m->variadic ? argc < m->param_count : argc != m->param_count) {
    if (m->param_count == 0 && argc == 1 && !args[0].raw_count) {
      argc = 0;
    } else {
      c99_error(c, t->line, t->file, "macro %s expects %zu arguments, got %zu", m->name,
                m->param_count, argc);
    }
  }
  CHide *hideset = hide_common(p, t->hideset, tokens[i - 1].hideset);
  invoke_macro(c, p, m, t, args, argc, hide_with(p, hideset, m->name));
  if (args != small) {
    free(args);
  }
  return i;
}

/* A replacement ended before tokens[i]. If its last word was the name of a macro and an
 * argument list follows, that is a call too. Returns the index behind it. */
static size_t finish_waiting(C99 *c, CPreproc *p, CTok *tokens, size_t count,
                             size_t i) {
  while (p->waits && i < count) {
    if (tokens[i].kind != '(') {
      emit_waiting(p);
      break;
    }
    CTok name = p->waiting;
    p->waits = 0;
    i = call_macro(c, p, macro_find(p, name.text), &name, tokens, count, i + 1);
  }
  return i;
}

static void expand_stream(C99 *c, CPreproc *p, CTok *tokens, size_t count) {
  if (p->depth > 200) {
    c99_error(c, tokens[0].line, tokens[0].file, "macro expansion nested too deeply");
  }
  /* Emit unchanged tokens together, before each expansion and at EOF. */
  size_t i = 0, start = 0;
  while (i < count) {
    if (tokens[i].kind == C_TOK_PP_NUMBER && p->final_output) {
      c99_error(c, tokens[i].line, tokens[i].file, "invalid numeric constant '%s'",
                tokens[i].text);
    }
    if (may_name_macro(p->macros, tokens[i].kind)) {
      const CTok *t = &tokens[i];
      if (t->text[0] == '_' && !strcmp(t->text, "_Pragma") && i + 3 < count &&
          tokens[i + 1].kind == '(' && tokens[i + 2].kind == C_TOK_STRING &&
          tokens[i + 3].kind == ')') {
        if (c->linux_c) {
          linux_pragma_text(c, p, t + 2);
        }
        emit_run(p, tokens + start, i - start);
        i += 4;
        start = i;
        continue;
      }
      if (t->text[0] == 'Z' &&
          (!strcmp(t->text, "ZX_NAME") || !strcmp(t->text, "ZX_TYPE_NAME")) &&
          i + 3 < count && tokens[i + 1].kind == '(' &&
          tokens[i + 2].kind == C_TOK_STRING && tokens[i + 3].kind == ')') {
        /* The annotations with an argument: the declared public name of a
           member or a type whose C spelling had to differ. The argument is
           a plain string literal; its text is the name. */
        const char *raw = tokens[i + 2].text;
        size_t len = strlen(raw);
        if (len >= 2 && raw[0] == '"' && raw[len - 1] == '"') {
          len -= 2;
          raw += 1;
        }
        char *value = source_alloc(&c->frontend->arena, len + 1);
        memcpy(value, raw, len);
        value[len] = 0;
        add_annotation(c, t)->value = value;
        emit_run(p, tokens + start, i - start);
        i += 4;
        start = i;
        continue;
      }
      CMacro *m = macro_find(p, t->text);
      if (m && !hidden(t, m->name)) {
        if (!m->is_function) {
          emit_run(p, tokens + start, i - start);
          start = i + 1;
          if (t->text[0] == 'Z' && annotation_name(t->text)) {
            add_annotation(c, t);
            i++;
            continue;
          }
          /* Object-like: splice a copied body with the token's hideset plus
           * this macro, then rescan. */
          if (m->joins) {
            invoke_macro(c, p, m, t, NULL, 0, hide_with(p, t->hideset, m->name));
          } else if (m->body_count) {
            CTok single;
            CTok *body =
                m->body_count == 1 ? &single : malloc(m->body_count * sizeof *body);
            if (!body) {
              zx_error("out of memory");
            }
            /* Hide sets are immutable. Every token in this replacement
             * has the same expansion history and use site. */
            CHide *hide = hide_with(p, t->hideset, m->name);
            for (size_t k = 0; k < m->body_count; k++) {
              body[k] = m->body[k];
              body[k].hideset = hide;
              body[k].line = t->line;
              body[k].file = t->file;
            }
            body[0].blank = t->blank;
            p->depth++;
            expand_stream(c, p, body, m->body_count);
            p->depth--;
            if (body != &single) {
              free(body);
            }
          } else {
            p->blank |= t->blank;
          }
          start = i = finish_waiting(c, p, tokens, count, i + 1);
          continue;
        }
        if (i + 1 < count && tokens[i + 1].kind == '(') {
          emit_run(p, tokens + start, i - start);
          i = call_macro(c, p, m, t, tokens, count, i + 2);
          start = i = finish_waiting(c, p, tokens, count, i);
          continue;
        }
        if (i + 1 == count && p->depth) {
          emit_run(p, tokens + start, i - start);
          p->waiting = *t;
          p->waits = 1;
          return;
        }
      }
    }
    i++;
  }
  if (start < count) {
    emit_run(p, tokens + start, count - start);
  }
  if (!p->depth) {
    emit_waiting(p);
  }
}

struct C99HeaderTokens {
  struct C99HeaderTokens *next;
  const char *path, *guard;
  char *text;
  size_t length, count;
  CTok *tokens;
};

/* Validate every byte on every open, even for a guarded include. On the
 * first difference, retain the prefix already read and finish this same
 * stream so a concurrent edit cannot splice in a different second read. */
static char *read_header(C99 *c, FILE *file, const char *path, size_t size,
                         size_t *length) {
  for (struct C99HeaderTokens *h = c->frontend->c99_headers; h; h = h->next) {
    if (h->length != size || strcmp(h->path, path)) {
      continue;
    }
    size_t at = 0;
    while (at < size) {
      char block[8192];
      size_t n = size - at < sizeof block ? size - at : sizeof block;
      size_t got = fread(block, 1, n, file);
      if (got != n || memcmp(block, h->text + at, n)) {
        char *text = source_alloc(&c->frontend->arena, size + 1);
        memcpy(text, h->text, at);
        memcpy(text + at, block, got);
        at += got;
        if (got == n && at < size) {
          at += fread(text + at, 1, size - at, file);
        }
        *length = at;
        return text;
      }
      at += n;
    }
    compiler_profile_count("c99.header.storage.bytes_reused", size);
    *length = size;
    return h->text;
  }
  char *text = source_alloc(&c->frontend->arena, size + 1);
  *length = fread(text, 1, size, file);
  return text;
}

static char *read_input(C99 *c, const char *path, size_t *length) {
#ifdef ZIRAN_COMPILER_ZX
  if (!c->frontend->overlays) {
    char *bytes = compiler_read_bytes(path, length);
    if (!bytes) {
      return NULL;
    }
    for (struct C99HeaderTokens *h = c->frontend->c99_headers; h; h = h->next) {
      if (h->length == *length && !strcmp(h->path, path) &&
          !memcmp(h->text, bytes, *length)) {
        free(bytes);
        compiler_profile_count("c99.header.storage.bytes_reused", *length);
        return h->text;
      }
    }
    char *text = source_text(&c->frontend->arena, bytes, *length);
    free(bytes);
    return text;
  }
#endif
  FILE *file = frontend_open(c->frontend, path);
  if (!file) {
    return NULL;
  }
  fseek(file, 0, SEEK_END);
  long size = ftell(file);
  fseek(file, 0, SEEK_SET);
  if (size < 0) {
    fclose(file);
    return NULL;
  }
  size_t read;
  char *text = read_header(c, file, path, (size_t)size, &read);
  fclose(file);
  if (read != (size_t)size) {
    c->frontend->include_inputs = NULL;
  }
  *length = read;
  return text;
}

static char *read_file(C99 *c, const char *path) {
  size_t read;
  char *text = read_input(c, path, &read);
  if (!text) {
    return NULL;
  }
  SourceOverlay **inputs = c->frontend->include_inputs;
  if (inputs) {
    /* Headers can occur repeatedly, even within a single translation unit.
       Never publish an image built from two versions of the same path. */
    for (SourceOverlay *h = *inputs; h; h = h->next) {
      if (!strcmp(h->path, path)) {
        if (read != h->length || (text != h->text && memcmp(text, h->text, read))) {
          c->frontend->include_inputs = NULL;
        }
        return text;
      }
    }
    SourceOverlay *h = source_alloc(&c->frontend->arena, sizeof *h);
    *h = (SourceOverlay){path, text, read, *inputs};
    *inputs = h;
  }
  return text;
}

static char *directory_of(C99 *c, const char *path) {
  const char *slash = strrchr(path, '/');
  if (!slash) {
    return source_text(&c->frontend->arena, ".", 1);
  }
  return source_text(&c->frontend->arena, path, (size_t)(slash - path));
}

/* Quoted includes reach sibling directories with "..", and every recorded
   header name must stay traversal-free, so collapse the join lexically.
   Module paths resolve their symlinks before reaching this file, which is
   what makes the collapse name the same file the preprocessor opens. */
static char *collapse_include(Arena *arena, const char *dir, const char *spelling) {
  char *joined = package_path(arena, dir, spelling), *path, *save;
  host_normalize(joined);
  size_t root = host_root_length(joined), length = root;
  path = source_alloc(arena, strlen(joined) + 2);
  memcpy(path, joined, root);
  for (char *part = strtok_r(joined + root, "/", &save); part;
       part = strtok_r(NULL, "/", &save)) {
    if (!strcmp(part, ".")) {
      continue;
    }
    if (!strcmp(part, "..")) {
      while (length > root && path[length - 1] != '/') {
        length--;
      }
      if (length > root) {
        length--;
      }
      continue;
    }
    if (length > root) {
      path[length++] = '/';
    }
    size_t n = strlen(part);
    memcpy(path + length, part, n);
    length += n;
  }
  path[length] = 0;
  return path;
}

#include "linux_headers.h"

/* Reads and lexes an included file, appending its tokens to the scan source. */
static char *include_source(C99 *c, const char *spelling, size_t line, const char *from,
                            int angle, const char **resolved) {
  Arena *arena = &c->frontend->arena;
  const char *root = c->frontend->compiler_root;
  if (c->linux_c) {
    char *found = linux_include(c, spelling, from, angle, 0, resolved);
    if (!found) {
      c99_error(c, line, from, "cannot find included file %s", spelling);
    }
    return found;
  }
  if (!angle) {
    const char *relative = collapse_include(arena, directory_of(c, from), spelling);
    char *text = read_file(c, relative);
    if (text) {
      *resolved = relative;
      return text;
    }
    /* A new relative file could shadow a compiler header on the next run. */
    c->frontend->include_inputs = NULL;
  }
  for (const char *const *arg = c->frontend->c_defines; arg && *arg; arg++) {
    if (!strcmp(*arg, "-include")) {
      arg++;
    } else if (!strcmp(*arg, "-I")) {
      const char *path = package_path(arena, *++arg, spelling);
      char *text = read_file(c, path);
      if (text) {
        *resolved = path;
        return text;
      }
    }
  }
  const char *prefix = "ziran/dependencies/";
  size_t prefix_size = strlen(prefix);
  int dependency = angle && !strncmp(spelling, prefix, prefix_size);
  const char *path;
  if (dependency) {
    const char *name = spelling + prefix_size;
    if (!package_subpath(name)) {
      c99_error(c, line, from, "invalid SDK dependency include %s", spelling);
    }
    const char *cache = package_project_cache(arena, root);
    path = package_path(arena, package_path(arena, cache, "dependencies"), name);
  } else {
    const char *headers =
        package_path(arena, root, "src/compiler/frontends/c99/include");
    path = package_path(arena, headers, spelling);
  }
  char *text = read_file(c, path);
  if (!text && strchr(spelling, '/') && strchr(strchr(spelling, '/') + 1, '/')) {
    /* A package-quoted include addresses a locked dependency's sources by
       name, exactly like a dotted import: the owner/package prefix picks
       the package through the same resolver the imports use, and the rest
       of the spelling names the published file. */
    path = package_resolve(c->frontend, spelling, PACKAGE_SOURCE);
    text = read_file(c, path);
  }
  if (!text) {
    c99_error(c, line, from,
              dependency ? "cannot find %s in the SDK cache; prepare the dependency"
                         : "cannot find included file %s",
              spelling);
  }
  *resolved = path;
  return text;
}

typedef enum { BRANCH_WAITING, BRANCH_ACTIVE, BRANCH_PAST } CBranch;

static size_t directive_end(const CTok *tokens, size_t count, size_t at) {
  size_t end = at + 1;
  while (end < count && tokens[end].line == tokens[at].line &&
         tokens[end].file == tokens[at].file) {
    end++;
  }
  return end;
}

/* Recognize only a complete #ifndef NAME / #define NAME / ... / #endif
 * envelope. An outer else/elif, trailing tokens, or unmatched conditional
 * keeps the ordinary directive walk. The current macro table still decides
 * whether each include is skipped; a header that undefines its guard works. */
static const char *header_guard(const CTok *tokens, size_t count) {
  if (count < 8 || tokens[0].kind != '#' || tokens[1].kind != C_TOK_NAME ||
      strcmp(tokens[1].text, "ifndef") || tokens[2].kind != C_TOK_NAME ||
      directive_end(tokens, count, 0) != 3 || tokens[3].kind != '#' ||
      tokens[4].kind != C_TOK_NAME || strcmp(tokens[4].text, "define") ||
      tokens[5].kind != C_TOK_NAME || strcmp(tokens[2].text, tokens[5].text) ||
      directive_end(tokens, count, 3) != 6) {
    return NULL;
  }
  size_t depth = 1;
  for (size_t at = 6; at < count;) {
    if (tokens[at].kind != '#' || (at && tokens[at - 1].line == tokens[at].line &&
                                   tokens[at - 1].file == tokens[at].file)) {
      at++;
      continue;
    }
    size_t end = directive_end(tokens, count, at);
    if (at + 1 < end) {
      const char *word = tokens[at + 1].text;
      if (!strcmp(word, "if") || !strcmp(word, "ifdef") || !strcmp(word, "ifndef")) {
        depth++;
      } else if (!strcmp(word, "endif")) {
        if (!--depth) {
          return end == count && end == at + 2 ? tokens[2].text : NULL;
        }
      } else if (depth == 1 && (!strcmp(word, "else") || !strcmp(word, "elif"))) {
        return NULL;
      }
    }
    at = end;
  }
  return NULL;
}

/* Resolution and reading always happen before this lookup. Reusing only the
 * raw lexer output keeps directives, macro state and include search order live.
 * Compare the consumed bytes, not timestamps: overlays and same-size edits must
 * invalidate too. Cached tokens never acquire expansion hide sets. */
static CTok *header_tokens(C99 *c, const char *path, char *text, size_t length,
                           size_t *count, const char **guard) {
  Frontend *f = c->frontend;
  for (struct C99HeaderTokens *h = f->c99_headers; h; h = h->next) {
    if (h->length == length && !strcmp(h->path, path) &&
        (h->text == text || !memcmp(h->text, text, length))) {
      compiler_profile_count("c99.header.lex.hits", 1);
      compiler_profile_count("c99.header.lex.bytes_reused", length);
      *count = h->count;
      if (guard) {
        *guard = h->guard;
      }
      return h->tokens;
    }
  }
  compiler_profile_count("c99.header.lex.misses", 1);
  compiler_profile_count("c99.header.lex.bytes_read", length);
  C99 nested = {.frontend = f, .linux_c = c->linux_c};
  c99_lex(&nested, path, text, length);
  struct C99HeaderTokens *h = source_alloc(&f->arena, sizeof *h);
  h->next = f->c99_headers;
  h->path = path;
  h->text = text;
  h->length = length;
  h->count = nested.count;
  h->guard = header_guard(nested.tokens, nested.count);
  /* Keep the lexer storage, including a zero lookahead slot for an empty
   * header or one ending exactly at the allocation boundary. */
  h->tokens = nested.tokens;
  if (nested.count == nested.capacity_tokens) {
    h->tokens = realloc(h->tokens, (nested.count + 1) * sizeof *h->tokens);
    if (!h->tokens) {
      zx_error("out of memory");
    }
  }
  h->tokens[nested.count] = (CTok){0};
  f->c99_headers = h;
  *count = h->count;
  if (guard) {
    *guard = h->guard;
  }
  return h->tokens;
}

/* This compiler-owned entry runs outside the application's macro namespace.
 * Use the regular header reader so overlays and include fingerprints still
 * cover the startup code. No directives or macro expansion are needed. */
void c99_main_arguments(C99 *c) {
  Frontend *f = c->frontend;
  const char *path = package_path(&f->arena, f->compiler_root,
                                  "src/compiler/frontends/c99/include/__main_args.h");
  char *text = read_file(c, path);
  if (!text) {
    c99_error(c, c->line, c->file, "cannot read C entry header %s", path);
  }
  size_t count;
  CTok *tokens = header_tokens(c, path, text, strlen(text), &count, NULL);
  const CTok **input = source_alloc(&f->arena, (count + 1) * sizeof *input);
  static const CTok end = {.kind = C_TOK_END};
  for (size_t i = 0; i < count; i++) {
    input[i] = tokens + i;
  }
  input[count] = &end;
  c->at = input;
}

void c99_free_headers(Frontend *f) {
  while (f->c99_headers) {
    struct C99HeaderTokens *h = f->c99_headers;
    f->c99_headers = h->next;
    free(h->tokens);
  }
}

void c99_preprocess(C99 *c) {
  const char *guards_setting = getenv("ZIRAN_C99_HEADER_GUARDS");
  if (guards_setting && strcmp(guards_setting, "0") && strcmp(guards_setting, "1")) {
    zx_error("ZIRAN_C99_HEADER_GUARDS must be 0 or 1");
  }
  int use_guards = !guards_setting || strcmp(guards_setting, "0");
  /* All expansion streams share macros and hide sets. Their lifetime ends
     before parsing, including definitions removed by #undef or replaced. */
  Arena scratch = {0};
  CMacros macros = {.measured = compiler_profile_enabled()};
  CPreproc p = {.scratch = &scratch, .macros = &macros, .final_output = 1, .parser = c};

  /* ZX is a freestanding C99 target. Predefined macros participate in #if,
   * defined(), and argument expansion exactly like ordinary object macros. */
  static const struct {
    const char *name, *value;
  } definitions[] = {{"__STDC__", "1"},         {"__STDC_VERSION__", "199901L"},
                     {"__STDC_HOSTED__", "0"},  {"__ATOMIC_RELAXED", "0"},
                     {"__ATOMIC_CONSUME", "1"}, {"__ATOMIC_ACQUIRE", "2"},
                     {"__ATOMIC_RELEASE", "3"}, {"__ATOMIC_ACQ_REL", "4"},
                     {"__ATOMIC_SEQ_CST", "5"}};

  enum { predefined_count = sizeof definitions / sizeof *definitions };

  CTok constants[predefined_count] = {0};
  CMacro predefined[predefined_count] = {0};
  for (int n = 0; n < predefined_count && !c->linux_c; n++) {
    constants[n].text = definitions[n].value;
    constants[n].length = strlen(constants[n].text);
    c99_number_token(&constants[n]);
    predefined[n].name = definitions[n].name;
    predefined[n].hash = macro_hash(predefined[n].name);
    predefined[n].body = &constants[n];
    predefined[n].body_count = 1;
    macro_insert(&p, &predefined[n]);
  }
  if (c->linux_c) {
    linux_macros(c, &p);
  }
  if (c->frontend->c_defines) {
    command_defines(c, &p);
  }
  CTok *body = NULL, *joined = NULL;
  size_t body_count = 0, joined_capacity = 0;
  CBranch *skip = NULL;
  size_t skip_count = 0, skip_capacity = 0;

  /* Suspend the parent stream instead of shifting the rest of a translation
   * unit for each include. Macro and conditional state span all streams. */
  typedef struct Input {
    struct Input *parent;
    CTok *tokens;
    size_t count, resume;
    int shared;
  } Input;

  Input *parent = NULL;
  /* Process forced headers in command order, then resume the source. Like
   * a quoted include, each can include siblings and sees every -D option. */
  Input **tail = &parent;
  for (const char *const *arg = c->frontend->c_defines; arg && *arg; arg++) {
    if (!strcmp(*arg, "-I") || (c->linux_c && !strcmp(*arg, "-U"))) {
      arg++;
    } else if (!strcmp(*arg, "-include")) {
      const char *path = *++arg;
      char *text = read_file(c, path);
      if (!text) {
        text = include_source(c, path, 1, "<command line>", 1, &path);
      }
      Input *item = source_alloc(&scratch, sizeof *item);
      item->tokens = header_tokens(c, path, text, strlen(text), &item->count, NULL);
      item->shared = 1;
      *tail = item;
      tail = &item->parent;
    }
  }
  if (parent) {
    *tail = source_alloc(&scratch, sizeof **tail);
    **tail = (Input){NULL, c->tokens, c->count, 0, 0};
    c->count = 0;
  }
  int shared = 0;
  size_t i = 0;
  while (i < c->count || parent) {
    if (i == c->count) {
      c->tokens = parent->tokens;
      c->count = parent->count;
      i = parent->resume;
      shared = parent->shared;
      parent = parent->parent;
      continue;
    }
    CTok *tokens = c->tokens;
    CTok t = tokens[i];
    /* Directives start at the beginning of a logical line; the file must
     * match too, because included tokens splice in with their own lines. */
    if (t.kind == '#' &&
        (i == 0 || tokens[i - 1].file != t.file || tokens[i - 1].line != t.line)) {
      /* Expand with the definitions active at this point, before a directive
       * changes them. Delaying until EOF loses #undef and redefinition scope. */
      p.joined = body == joined;
      expand_stream(c, &p, body, body_count);
      body_count = 0;
      /* Directive: find the end of the logical line. */
      size_t end = i + 1;
      while (end < c->count && tokens[end].file == t.file &&
             tokens[end].line == t.line) {
        end++;
      }
      int skipping = skip_count && skip[skip_count - 1] != BRANCH_ACTIVE;
      CTok *word = i + 1 < end ? &tokens[i + 1] : NULL;
      int word_kind = word ? word->kind : 0;
      const char *word_text = word ? word->text : NULL;
      /* #if and #else use C keywords; other directives are plain names. */
      int word_is_word = word_kind == C_TOK_NAME ||
                         (word_kind >= C_KW_AUTO && word_kind <= C_KW_IMAGINARY);
      int conditional =
          word_is_word && (!strcmp(word_text, "if") || !strcmp(word_text, "ifdef") ||
                           !strcmp(word_text, "ifndef"));
      int else_like =
          word_is_word && (!strcmp(word_text, "else") || !strcmp(word_text, "elif"));
      int endif_like = word_is_word && !strcmp(word_text, "endif");
      if (skipping && !conditional && !else_like && !endif_like) {
        i = end;
        continue;
      }
      if (conditional) {
        int value = 0;
        if (skipping) {
          value = 0;
        } else if (!strcmp(word_text, "if")) {
          value = condition_value(c, &p, i + 2, end) != 0;
        } else if (!strcmp(word_text, "ifdef")) {
          value = i + 2 < end && parameter_token(tokens[i + 2].kind) &&
                  macro_find(&p, tokens[i + 2].text) != NULL;
        } else {
          value = !(i + 2 < end && parameter_token(tokens[i + 2].kind) &&
                    macro_find(&p, tokens[i + 2].text) != NULL);
        }
        if (skip_count == skip_capacity) {
          skip_capacity = skip_capacity ? skip_capacity * 2 : 8;
          skip = realloc(skip, skip_capacity * sizeof *skip);
          if (!skip) {
            zx_error("out of memory");
          }
        }
        skip[skip_count++] =
            skipping ? BRANCH_PAST : (value ? BRANCH_ACTIVE : BRANCH_WAITING);
        i = end;
        continue;
      }
      if (else_like) {
        if (!skip_count) {
          c99_error(c, t.line, t.file, "#%s without #if", word_text);
        }
        CBranch *branch = &skip[skip_count - 1];
        if (*branch != BRANCH_WAITING) {
          *branch = BRANCH_PAST;
        } else if (!strcmp(word_text, "else") ||
                   condition_value(c, &p, i + 2, end) != 0) {
          *branch = BRANCH_ACTIVE;
        }
        i = end;
        continue;
      }
      if (endif_like) {
        if (!skip_count) {
          c99_error(c, t.line, t.file, "#endif without #if");
        }
        skip_count--;
        i = end;
        continue;
      }
      if (word_is_word && !strcmp(word_text, "define")) {
        size_t at = i + 2;
        define_macro(c, &p, &at, end);
        i = end;
        continue;
      }
      if (word_is_word && !strcmp(word_text, "undef")) {
        if (i + 2 < end && parameter_token(tokens[i + 2].kind)) {
          macro_remove(&p, tokens[i + 2].text);
        }
        i = end;
        continue;
      }
      if (word_is_word && !strcmp(word_text, "error")) {
        char message[512] = {0};
        size_t used = 0;
        for (size_t k = i + 2; k < end && used + 2 < sizeof message; k++) {
          size_t n = tokens[k].length;
          if (used + n + 1 >= sizeof message) {
            break;
          }
          if (k > i + 2) {
            message[used++] = ' ';
          }
          memcpy(message + used, tokens[k].text, n);
          used += n;
        }
        message[used] = 0;
        c99_error(c, t.line, t.file, "#error %s", message);
      }
      if (word_is_word && !strcmp(word_text, "line")) {
        CPreproc sub = {.scratch = &scratch, .macros = p.macros};
        expand_stream(c, &sub, tokens + i + 2, end - i - 2);
        if (!sub.out_count || sub.out_count > 2 || sub.out[0].kind != C_TOK_INT ||
            !sub.out[0].value.integer || sub.out[0].value.integer > 2147483647 ||
            (sub.out_count == 2 && sub.out[1].kind != C_TOK_STRING)) {
          c99_error(c, t.line, t.file, "invalid #line directive");
        }
        const char *file = t.file;
        if (sub.out_count == 2) {
          char *path = source_alloc(&c->frontend->arena, sub.out[1].length + 1);
          memcpy(path, sub.out[1].text, sub.out[1].length);
          path[sub.out[1].length] = 0;
          file = path;
        }
        /* #line is the only directive that edits raw input tokens. */
        if (shared) {
          size_t bytes = c->count * sizeof *tokens;
          c->tokens = tokens =
              memcpy(source_alloc(&c->replacements, bytes), tokens, bytes);
          shared = 0;
        }
        for (size_t j = end; j < c->count && tokens[j].file == t.file; j++) {
          tokens[j].line = (tokens[j].line - t.line - 1) + sub.out[0].value.integer;
          tokens[j].file = file;
        }
        free(sub.out);
        i = end;
        continue;
      }
      if (c->linux_c && word_is_word && !strcmp(word_text, "pragma")) {
        linux_pragma(c, &p, tokens + i, tokens + i + 2, end - i - 2);
      }
      if (!word || (word_is_word &&
                    (!strcmp(word_text, "warning") || !strcmp(word_text, "pragma")))) {
        i = end;
        continue;
      }
      int include_next =
          c->linux_c && word_is_word && !strcmp(word_text, "include_next");
      if (word_is_word && (!strcmp(word_text, "include") || include_next)) {
        if (i + 2 >= end) {
          c99_error(c, t.line, t.file, "#include needs a file");
        }
        CTok *target = &tokens[i + 2];
        char *spelling = NULL;
        int angle = 0;
        if (target->kind == C_TOK_STRING) {
          spelling = source_alloc(&c->frontend->arena, target->length + 1);
          memcpy(spelling, target->text, target->length);
          spelling[target->length] = 0;
        } else if (target->kind == '<') {
          size_t k = i + 3;
          size_t total = 0;
          while (k < end && tokens[k].kind != '>') {
            total += tokens[k].length;
            k++;
          }
          if (k >= end) {
            c99_error(c, t.line, t.file, "missing > after #include");
          }
          spelling = source_alloc(&c->frontend->arena, total + 1);
          size_t used = 0;
          for (size_t n = i + 3; n < k; n++) {
            memcpy(spelling + used, tokens[n].text, tokens[n].length);
            used += tokens[n].length;
          }
          spelling[used] = 0;
          angle = 1;
        } else {
          /* Computed include: macro-expand the rest of the line. */
          CPreproc sub = {.scratch = &scratch, .macros = p.macros};
          expand_stream(c, &sub, &tokens[i + 2], end - i - 2);
          if (!sub.out_count ||
              (sub.out[0].kind == '<'
                   ? sub.out_count < 3 || sub.out[sub.out_count - 1].kind != '>'
                   : sub.out_count != 1 || sub.out[0].kind != C_TOK_STRING)) {
            c99_error(c, t.line, t.file, "bad #include form");
          }
          angle = sub.out[0].kind == '<';
          size_t stop = angle ? sub.out_count - 1 : 1;
          size_t total = 0;
          for (size_t k = angle ? 1 : 0; k < stop; k++) {
            total += sub.out[k].length;
          }
          spelling = source_alloc(&c->frontend->arena, total + 1);
          size_t used = 0;
          for (size_t k = angle ? 1 : 0; k < stop; k++) {
            memcpy(spelling + used, sub.out[k].text, sub.out[k].length);
            used += sub.out[k].length;
          }
          spelling[used] = 0;
          free(sub.out);
        }
        const char *resolved = NULL;
        char *text =
            include_next
                ? linux_include(c, spelling, t.file, angle, 1, &resolved)
                : include_source(c, spelling, t.line, t.file, angle, &resolved);
        if (!text) {
          c99_error(c, t.line, t.file, "cannot find included file %s", spelling);
        }
        if (c->linux_c && macro_find(&p, resolved)) {
          i = end; /* #pragma once */
          continue;
        }
        size_t count;
        const char *guard = NULL;
        CTok *included = header_tokens(c, resolved, text, strlen(text), &count, &guard);
        if (use_guards && guard && macro_find(&p, guard)) {
          compiler_profile_count("c99.header.guard.hits", 1);
          compiler_profile_count("c99.header.guard.tokens_skipped", count);
          i = end;
          continue;
        }
        Input *saved = source_alloc(&scratch, sizeof *saved);
        *saved = (Input){parent, tokens, c->count, end, shared};
        parent = saved;
        c->tokens = included;
        c->count = count;
        shared = 1;
        i = 0;
        continue;
      }
      if (!skipping) {
        c99_error(c, t.line, t.file, "unknown preprocessor directive #%s",
                  word_text ? word_text : "?");
      }
      i = end;
      continue;
    }
    if (skip_count && skip[skip_count - 1] != BRANCH_ACTIVE) {
      i++;
      continue;
    }
    /* With no pending invocation, ordinary tokens can go straight into
     * parser order while looking for the next directive. Stop before any
     * candidate for expansion, annotation, pragma or numeric diagnostic.
     * The remaining run can still straddle an include return. */
    if (!body_count && t.kind != '#') {
      reserve_input(&p, c->count - i);
      const CTok **out = c->input + p.out_count;
      size_t first = i;
      for (; i < c->count; i++) {
        const CTok *item = tokens + i;
        if (item->kind == '#' || item->kind == C_TOK_PP_NUMBER) {
          break;
        }
        if (may_name_macro(&macros, item->kind)) {
          const char *name = item->text;
          if (*name == '_' || *name == 'Z' || macro_prefix(&macros, name)) {
            break;
          }
          if (macros.measured) {
            macros.lookups++;
          }
        }
        *out++ = item;
      }
      p.out_count += i - first;
      if (i == c->count || tokens[i].kind == '#') {
        continue;
      }
    }
    /* Borrow each active run directly from its input. A macro invocation may
     * straddle an include return, so join disjoint runs before rescanning. */
    size_t start = i++;
    while (i < c->count && tokens[i].kind != '#') {
      i++;
    }
    size_t length = i - start;
    if (!body_count) {
      body = tokens + start;
    } else {
      if (body != joined) {
        append_tokens(&joined, &joined_capacity, 0, body, body_count);
      }
      append_tokens(&joined, &joined_capacity, body_count, tokens + start, length);
      body = joined;
    }
    body_count += length;
  }
  free(skip);
  /* Flush the last source span using its active macro definitions. */
  p.joined = body == joined;
  expand_stream(c, &p, body, body_count);
  free(joined);
  source_free(&scratch);
  compiler_profile_count("c99.macro.lookups", macros.lookups);
  compiler_profile_count("c99.macro.probes", macros.probes);
  c->count = p.out_count;
  /* Include an end token even for empty translation units. It belongs only
   * to the parser, outside the preprocessed token count and macro rescans. */
  static const CTok end = {.kind = C_TOK_END};
  p.joined = 0;
  emit_run(&p, &end, 1);
  c->at = c->input;
}
