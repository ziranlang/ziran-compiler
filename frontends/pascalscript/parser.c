/* Pascal Script syntax and lexical scopes are resolved here. As in the Kotlin
 * frontend, the normalized program exists only in the compiler arena. */
#include "parser.h"
#include "../../core/language.h"
#include "ps_bindings.h"
#include "ps_lexer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const char *Text;
typedef struct Kind Kind;

struct Kind {
  Text name, normalized, initial;
  Kind *element;
  int low, count;
};

static Kind integer = {.name = "Integer", .normalized = "number", .initial = "0"},
            real = {.name = "Real", .normalized = "number", .initial = "0"},
            boolean = {.name = "Boolean", .normalized = "boolean", .initial = "false"},
            string = {.name = "String", .normalized = "string", .initial = "\"\""},
            nothing = {.name = "procedure", .normalized = "void"};

typedef struct Binding Binding;

struct Binding {
  Text name, id, declaration, spelling, constant;
  Kind *type;
  Binding *outer, *params, *next;
  int routine, readonly, reference, alias, host, forward;
};

typedef struct {
  Kind *type;
  Text code, box;
} Value;

typedef struct {
  Source *src, *output;
  Binding *names, *scope, *routine, *result;
  unsigned serial, loops, depth;
  size_t used, capacity;
  int division;
  unsigned builtin_flags;
  struct Aggregate *aggregates;
  struct Callback *callbacks;
  int sets;
  PsToken *tok;
  PsBinding *bindings;
  Binding *imports;
} Parser;

static int eq(Text a, Text b) {
  return !strcmp(a, b);
}

static Text fmt(Parser *p, Text format, ...) {
  va_list args;
  va_start(args, format);
  int n = vsnprintf(NULL, 0, format, args);
  va_end(args);
  if (n < 0) {
    source_error(p->src, 0, "cannot format Pascal Script expression");
  }
  char *s = source_alloc(p->src->arena, (size_t)n + 1);
  va_start(args, format);
  vsnprintf(s, (size_t)n + 1, format, args);
  va_end(args);
  return s;
}

static _Noreturn void fail(Parser *p, Text message) {
  source_error(p->tok->source, p->tok->start, "Pascal Script: %s", message);
}

static int at(Parser *p, Text token) {
  return (p->tok->kind == TOK_NAME || p->tok->kind == TOK_OPERATOR) &&
         eq(p->tok->text, token);
}

static int take(Parser *p, Text token) {
  if (!at(p, token)) {
    return 0;
  }
  p->tok++;
  return 1;
}

static void need(Parser *p, Text token) {
  if (!take(p, token)) {
    fail(p, fmt(p, "expected '%s'", token));
  }
}

static Text name(Parser *p) {
  if (p->tok->kind != TOK_NAME) {
    fail(p, "expected identifier");
  }
  return p->tok++->text;
}

static void enter(Parser *p) {
  if (++p->depth > 256) {
    fail(p, "nesting limit exceeded");
  }
}

static void emit(Parser *p, Text code) {
  size_t len = strlen(code);
  Source *s = p->output;
  if (p->used + len + 1 > p->capacity) {
    p->capacity = 2 * (p->used + len + 1) + 1024;
    char *buf = source_alloc(s->arena, p->capacity);
    if (p->used) {
      memcpy(buf, s->text, p->used);
    }
    s->text = buf;
  }
  memcpy((char *)s->text + p->used, code, len + 1);
  p->used += len;
}

static Binding *find(Parser *p, Text name) {
  for (Binding *b = p->names; b; b = b->outer) {
    if (eq(name, b->name)) {
      return b;
    }
  }
  return NULL;
}

static Binding *declare(Parser *p, Text name) {
  for (Binding *b = p->names; b != p->scope; b = b->outer) {
    if (eq(name, b->name)) {
      fail(p, "duplicate declaration");
    }
  }
  Binding *b = source_alloc(p->src->arena, sizeof *b);
  b->name = name;
  b->id = fmt(p, "$p%u", ++p->serial);
  b->outer = p->names;
  p->names = b;
  return b;
}

static int numeric(Kind *t) {
  return t == &integer || t == &real;
}

static int same_type(Kind *a, Kind *b) {
  while (a != b) {
    if (!a->element || !b->element || a->low != b->low || a->count != b->count) {
      return 0;
    }
    a = a->element;
    b = b->element;
  }
  return 1;
}

static void check(Parser *p, Kind *expected, Kind *actual) {
  if (!same_type(expected, actual) && !(expected == &real && actual == &integer)) {
    fail(p, "incompatible types");
  }
}

static Value value(Kind *t, Text code) {
  return (Value){t, code, NULL};
}

/* A variable owns a cell. Passing the cell itself implements var parameters,
 * including two arguments that alias the same caller location. */
static Value variable(Parser *p, Binding *b) {
  if (!b || b->alias || b->routine || !b->type) {
    fail(p, "expected variable");
  }
  return (Value){b->type, fmt(p, "%s.v", b->id), b->readonly ? NULL : b->id};
}

static Value expression(Parser *p, int min);
static void statement(Parser *p);

static Kind *type(Parser *p);
static Value writable(Parser *p);
#include "aggregates.h"
#include "builtins.h"
#include "host.h"

/* Brackets are array constructors only in a typed array context. Preserve
 * ordinary set literals and copy each record or fixed-array value once. */
static Value expected_value(Parser *p, Kind *expected) {
  if (!expected || !expected->element || !take(p, "[")) {
    return expression(p, 1);
  }
  enter(p);
  /* A growing literal must not retain every prefix in the source arena.
   * Each nested constructor has its own buffer, independent of declarations
   * emitted by expressions while the elements are parsed. */
  Source literal = {.arena = p->src->arena};
  Parser items = {.output = &literal};
  emit(&items, "[");
  int count = 0;
  if (!take(p, "]")) {
    do {
      Value item = expected_value(p, expected->element);
      check(p, expected->element, item.type);
      emit(&items, count ? ",{v:" : "{v:");
      emit(&items, aggregate_copy(p, item));
      emit(&items, "}");
      count++;
    } while (take(p, ","));
    need(p, "]");
  }
  if (expected->count >= 0 && expected->count != count) {
    fail(p, "wrong array length");
  }
  p->depth--;
  emit(&items, "]");
  return value(expected, literal.text);
}

static Value call(Parser *p, Binding *b) {
  Text args = "";
  int parens = take(p, "(");
  for (Binding *a = b->params; a; a = a->next) {
    if (!parens) {
      fail(p, "missing arguments");
    }
    if (a != b->params) {
      need(p, ",");
    }
    Value x = b->host ? host_argument(p, a->type) : expected_value(p, a->type);
    /* A fixed array passed by value has zero-based open-array indices.
     * Keep its original type until aggregate_copy has copied the elements. */
    int open_array = !a->reference && a->type->element && a->type->count < 0 &&
                     x.type->element && x.type->count > 0;
    if (open_array) {
      if (!same_type(a->type->element, x.type->element)) {
        fail(p, "incompatible types");
      }
    } else {
      check(p, a->type, x.type);
    }
    if (a->reference && (!x.box || !same_type(x.type, a->type))) {
      fail(p, "var argument requires a writable variable of the declared type");
    }
    args = fmt(p, "%s%s%s", args, a == b->params ? "" : ",",
               a->reference ? x.box
               : b->host    ? x.code
                            : fmt(p, "{v:%s}", aggregate_copy(p, x)));
  }
  if (parens) {
    need(p, ")");
  }
  return value(b->type, fmt(p, "%s(%s)", b->id, args));
}

static void missing(Parser *p, Text identifier) {
  if (at(p, ".")) {
    fail(p, fmt(p, "host binding required for %s", identifier));
  }
  fail(p, fmt(p, "unknown identifier %s", identifier));
}

#include "procedural.h"

/* Addition is the only arithmetic operator on strings. Coalesce consecutive
 * literal terms even after a dynamic prefix, but leave a subscript attached
 * to its own term. */
static Value string_literal(Parser *p) {
  PsToken *last = p->tok;
  size_t length = last->text_length;
  while (last[1].kind == TOK_OPERATOR && eq(last[1].text, "+") &&
         last[2].kind == TOK_STRING &&
         !(last[3].kind == TOK_OPERATOR &&
           (eq(last[3].text, "[") || eq(last[3].text, ".")))) {
    last += 2;
    length += last->text_length;
  }
  char *out = source_alloc(p->src->arena, 4 * length + 3), *q = out;
  *q++ = '"';
  for (PsToken *t = p->tok;; t += 2) {
    for (size_t i = 0; i < t->text_length; i++) {
      unsigned char c = t->text[i];
      if (c < 32 || c == '"' || c == '\\') {
        snprintf(q, 5, "\\x%02x", c);
        q += 4;
      } else {
        *q++ = c;
      }
    }
    if (t == last) {
      break;
    }
  }
  *q++ = '"';
  *q = 0;
  p->tok = last + 1;
  return value(&string, out);
}

static Value primary(Parser *p) {
  if (take(p, "@")) {
    Binding *b = find(p, name(p));
    if (!b || !b->routine) {
      fail(p, "expected routine after @");
    }
    return value(callback_kind(p, b->params, b->type), b->id);
  }
  if (at(p, "[")) {
    return aggregate_literal(p);
  }
  if (take(p, "(")) {
    Value x = expression(p, 1);
    need(p, ")");
    return x;
  }
  if (at(p, "-") || at(p, "+") || at(p, "not")) {
    Text op = p->tok++->text;
    Value x = expression(p, 4);
    if (eq(op, "not")) {
      if (x.type == &boolean) {
        op = "!";
      } else {
        check(p, &integer, x.type);
        op = "~";
      }
    } else if (!numeric(x.type)) {
      fail(p, "expected numeric operand");
    }
    return value(x.type, fmt(p, "(%s(%s))", op, x.code));
  }
  if (take(p, "true")) {
    return value(&boolean, "true");
  }
  if (take(p, "false")) {
    return value(&boolean, "false");
  }
  PsToken *t = p->tok;
  if (t->kind == TOK_NUMBER) {
    p->tok++;
    int floating = t->text[0] != '$' && strpbrk(t->text, ".eE");
    char number[48];
    zx_format_number(t->number, number, sizeof number);
    return value(floating ? &real : &integer,
                 source_text(p->src->arena, number, strlen(number)));
  }
  if (t->kind == TOK_STRING) {
    return string_literal(p);
  }
  Text n = name(p);
  Binding *b = find(p, n);
  if (!b) {
    b = host_import(p, n);
  }
  if (!b) {
    if (!at(p, "(")) {
      missing(p, n);
    }
    return builtin(p, n);
  }
  if (b == p->routine && p->result && !at(p, "(")) {
    b = p->result;
  }
  if (!b->routine) {
    return variable(p, b);
  }
  if (b->type == &nothing) {
    fail(p, "procedure has no result");
  }
  return call(p, b);
}

typedef struct {
  Text token, op;
  int rank;
} Operator;

static const Operator operators[] = {
    {"=", "===", 1},   {"<>", "!==", 1},  {"<", "<", 1},   {">", ">", 1},
    {"<=", "<=", 1},   {">=", ">=", 1},   {"+", "+", 2},   {"-", "-", 2},
    {"or", "|", 2},    {"xor", "^", 2},   {"*", "*", 3},   {"/", "/", 3},
    {"div", "div", 3}, {"mod", "mod", 3}, {"and", "&", 3}, {"shl", "<<", 3},
    {"shr", ">>", 3},  {"in", "in", 1},   {NULL, NULL, 0}};

static Value expression(Parser *p, int min) {
  enter(p);
  Value a = indexed(p, primary(p));
  while (eq(a.type->name, "callback") && at(p, "(")) {
    a = indexed(p, indirect_call(p, a));
    if (a.type == &nothing) {
      fail(p, "procedure has no result");
    }
  }
  for (;;) {
    const Operator *o = operators;
    while (o->token && !at(p, o->token)) {
      o++;
    }
    if (o->rank < min) {
      break;
    }
    p->tok++;
    Value b = expression(p, o->rank + 1);
    Text op = o->op;
    Kind *type = a.type;
    if (eq(op, "in") || a.type == &ps_set || b.type == &ps_set) {
      a = aggregate_binary(p, a, op, b);
      continue;
    }
    if (o->rank == 1) {
      if (a.type->element || eq(a.type->name, "record") ||
          (!(numeric(a.type) && numeric(b.type)) && a.type != b.type)) {
        fail(p, "incompatible comparison");
      }
      type = &boolean;
    } else if (eq(op, "+") && a.type == &string) {
      check(p, &string, b.type);
    } else if (a.type == &boolean && (eq(op, "&") || eq(op, "|") || eq(op, "^"))) {
      check(p, &boolean, b.type);
      op = eq(op, "&") ? "&&" : eq(op, "|") ? "||" : "!==";
    } else if (eq(op, "+") || eq(op, "-") || eq(op, "*") || eq(op, "/") ||
               eq(op, "div") || eq(op, "mod")) {
      /* Pascal Script without PS_DELPHIDIV uses the operand types for
       * both division spellings. Only mod always requires integers. */
      if (eq(op, "mod")) {
        check(p, &integer, a.type);
        check(p, &integer, b.type);
      } else if (!numeric(a.type) || !numeric(b.type)) {
        fail(p, "expected numeric operands");
      }
      if (a.type == &real || b.type == &real) {
        type = &real;
      }
      if (eq(op, "/") || eq(op, "div") || eq(op, "mod")) {
        p->division = 1;
        a = value(type, fmt(p, "$quot(%s,%s,%d)", a.code, b.code,
                            type == &real ? 2 : eq(op, "mod")));
        continue;
      }
    } else {
      check(p, &integer, a.type);
      check(p, &integer, b.type);
    }
    a = value(type, fmt(p, "(%s %s %s)", a.code, op, b.code));
  }
  p->depth--;
  return a;
}

static void sequence(Parser *p, Text end) {
  /* Each caller has consumed its opener. Only begin and repeat accept
   * adjacent statements, even on one line. Keep the original tokens and
   * locations for diagnostics, including across include boundaries. */
  Text opener = p->tok[-1].text;
  int adjacent = eq(opener, "begin") || eq(opener, "repeat");
  while (!at(p, end)) {
    if (take(p, ";")) {
      continue;
    }
    /* A controlled body must end at a separator, else or end. The if
     * parser consumes its own else before returning to this list. */
    int controlled = at(p, "if") || at(p, "while") || at(p, "for") || at(p, "with");
    statement(p);
    if (controlled && at(p, "until")) {
      fail(p, "expected ';', else or end");
    }
    if (!at(p, end) && (!adjacent || controlled || p->tok->kind != TOK_NAME)) {
      need(p, ";");
    }
  }
  need(p, end);
}

static Value condition(Parser *p) {
  Value v = expression(p, 1);
  check(p, &boolean, v.type);
  return v;
}

static Value designator(Parser *p) {
  Text n = name(p);
  Binding *b = find(p, n);
  if (!b) {
    missing(p, n);
  }
  if (b && b == p->routine && p->result) {
    b = p->result;
  }
  return indexed(p, variable(p, b));
}

static Value writable(Parser *p) {
  Value v = designator(p);
  if (!v.box) {
    fail(p, "expected writable variable");
  }
  return v;
}

static void loop(Parser *p) {
  p->loops++;
  statement(p);
  p->loops--;
  emit(p, "}\n");
}

static void output(Parser *p) {
  Text text = "\"\"";
  if (take(p, "(") && !take(p, ")")) {
    do {
      Value a = expression(p, 1);
      if (a.type->element || eq(a.type->name, "record")) {
        fail(p, "cannot print array");
      }
      text = fmt(p, "%s + %s", text, a.code);
    } while (take(p, ","));
    need(p, ")");
  }
  emit(p, fmt(p, "$print(%s);\n", text));
}

#include "case.h"

/* Capture each selected record once. Field aliases shadow surrounding names
 * until the controlled statement ends, including in nested with blocks. */
static void with_statement(Parser *p) {
  Binding *outer = p->names;
  emit(p, "{");
  do {
    Value v = expression(p, 1);
    if (!eq(v.type->name, "record")) {
      fail(p, "with requires a record");
    }
    Text id = fmt(p, "$with%u", ++p->serial);
    emit(p, fmt(p, "const %s=%s;", id, v.code));
    for (Binding *f = ((Aggregate *)v.type)->fields; f; f = f->next) {
      Binding *alias = source_alloc(p->src->arena, sizeof *alias);
      alias->name = f->name;
      alias->id = fmt(p, "%s.%s", id, f->id);
      alias->type = f->type;
      alias->readonly = !v.box;
      alias->outer = p->names;
      p->names = alias;
    }
  } while (take(p, ","));
  need(p, "do");
  statement(p);
  p->names = outer;
  emit(p, "}");
}

static void protected_statement(Parser *p) {
  emit(p, "try{");
  while (!at(p, "finally") && !at(p, "except")) {
    if (at(p, "end") || p->tok->kind == TOK_END) {
      fail(p, "expected finally or except");
    }
    if (take(p, ";")) {
      continue;
    }
    statement(p);
    if (!at(p, "finally") && !at(p, "except") && !at(p, "end") &&
        p->tok->kind != TOK_END) {
      need(p, ";");
    }
  }
  if (take(p, "finally")) {
    emit(p, "}finally{");
  } else {
    need(p, "except");
    if (at(p, "on")) {
      fail(p, "typed exception handlers unsupported");
    }
    emit(p, "}catch($error){");
  }
  sequence(p, "end");
  emit(p, "}");
}

static void action(Parser *p) {
  if (take(p, "try")) {
    protected_statement(p);
    return;
  }
  if (take(p, "with")) {
    with_statement(p);
    return;
  }
  if (aggregate_action(p)) {
    return;
  }
  if (take(p, "case")) {
    case_statement(p);
    return;
  }
  if (take(p, "begin")) {
    emit(p, "{\n");
    sequence(p, "end");
    emit(p, "}\n");
  } else if (take(p, "if")) {
    Value c = condition(p);
    need(p, "then");
    emit(p, fmt(p, "if(%s){", c.code));
    statement(p);
    emit(p, "}");
    if (take(p, "else")) {
      emit(p, "else{");
      statement(p);
      emit(p, "}");
    }
  } else if (take(p, "while")) {
    Value c = condition(p);
    need(p, "do");
    emit(p, fmt(p, "while(%s){", c.code));
    loop(p);
  } else if (take(p, "repeat")) {
    emit(p, "do{");
    p->loops++;
    sequence(p, "until");
    p->loops--;
    Value c = condition(p);
    emit(p, fmt(p, "}while(!(%s));", c.code));
  } else if (take(p, "for")) {
    Value v = writable(p);
    check(p, &integer, v.type);
    need(p, ":=");
    Value start = expression(p, 1);
    check(p, &integer, start.type);
    int down = take(p, "downto");
    if (!down) {
      need(p, "to");
    }
    Value stop = expression(p, 1);
    check(p, &integer, stop.type);
    need(p, "do");
    unsigned i = ++p->serial;
    emit(p,
         fmt(p, "{%s=%s;const $end%u=%s;for(;%s%s$end%u;%s%s){", v.code, start.code, i,
             stop.code, v.code, down ? ">=" : "<=", i, v.code, down ? "--" : "++"));
    loop(p);
    emit(p, "}");
  } else if (at(p, "break") || at(p, "continue")) {
    if (!p->loops) {
      fail(p, "loop control outside loop");
    }
    emit(p, fmt(p, "%s;", name(p)));
  } else if (take(p, "exit")) {
    if (take(p, "(")) {
      if (!take(p, ")")) {
        if (!p->result) {
          fail(p, "only functions return a value");
        }
        Value x = expected_value(p, p->result->type);
        check(p, p->result->type, x.type);
        need(p, ")");
        emit(p, fmt(p, "%s.v=%s;break $exit;", p->result->id, aggregate_copy(p, x)));
        return;
      }
    }
    emit(p, p->result ? "break $exit;" : "return;");
  } else if (take(p, "writeln")) {
    output(p);
  } else if (at(p, "inc") || at(p, "dec")) {
    int up = take(p, "inc");
    if (!up) {
      need(p, "dec");
    }
    need(p, "(");
    Value v = writable(p);
    check(p, &integer, v.type);
    Value step = take(p, ",") ? expression(p, 1) : value(&integer, "1");
    check(p, &integer, step.type);
    need(p, ")");
    emit(p, fmt(p, "%s%s=%s;", v.code, up ? "+" : "-", step.code));
  } else if (!at(p, ";")) {
    Binding *b = p->tok->kind == TOK_NAME ? find(p, p->tok->text) : NULL;
    if (!b && p->tok->kind == TOK_NAME) {
      Text n = name(p);
      b = host_import(p, n);
      if (!b && builtin_statement(p, n)) {
        return;
      }
      if (!b) {
        missing(p, n);
      }
    }
    if (b && b->routine &&
        !(b == p->routine && p->result && eq(p->tok[1].text, ":="))) {
      if (!b->host) {
        p->tok++;
      }
      Value v = call(p, b);
      emit(p, fmt(p, "%s;", v.code));
    } else {
      Value v = designator(p);
      if (eq(v.type->name, "callback") && !at(p, ":=")) {
        Value result = indirect_call(p, v);
        emit(p, fmt(p, "%s;", result.code));
        return;
      }
      if (!v.box) {
        fail(p, "expected writable variable");
      }
      need(p, ":=");
      Value x = expected_value(p, v.type);
      check(p, v.type, x.type);
      emit(p, fmt(p, "%s=%s;", v.code, aggregate_copy(p, x)));
    }
  }
}

static void statement(Parser *p) {
  enter(p);
  Arena *arena = p->src->arena;
  SourcePosition *pos = source_alloc(arena, sizeof *pos);
  *pos = (SourcePosition){arena->positions, p->output, p->tok->source, p->used,
                          p->tok->start};
  arena->positions = pos;
  action(p);
  p->depth--;
}

static Kind *type(Parser *p) {
  if (at(p, "procedure") || at(p, "function")) {
    return procedural_type(p);
  }
  Kind *aggregate = aggregate_type(p);
  if (aggregate) {
    return aggregate;
  }
  return named_type(p, name(p));
}

static Kind *named_type(Parser *p, Text n) {
  /* Parameter names can coincide with an outer type, as in var t: T. */
  for (Binding *b = p->names; b; b = b->outer) {
    if (b->alias && b->type && eq(b->name, n)) {
      return b->type;
    }
  }
  if (eq(n, "integer") || eq(n, "longint") || eq(n, "byte") || eq(n, "word") ||
      eq(n, "smallint") || eq(n, "shortint") || eq(n, "cardinal")) {
    return &integer;
  }
  if (eq(n, "single") || eq(n, "real") || eq(n, "double") || eq(n, "extended")) {
    return &real;
  }
  if (eq(n, "boolean")) {
    return &boolean;
  }
  if (eq(n, "string") || eq(n, "ansistring") || eq(n, "widestring") || eq(n, "char") ||
      eq(n, "ansichar") || eq(n, "widechar")) {
    return &string;
  }
  fail(p, fmt(p, "unknown type %s", n));
}

static Binding *group(Parser *p) {
  Binding *first = NULL, **tail = &first;
  do {
    Binding *b = declare(p, name(p));
    *tail = b;
    tail = &b->next;
  } while (take(p, ","));
  need(p, ":");
  Kind *t = type(p);
  for (Binding *b = first; b; b = b->next) {
    b->type = t;
  }
  return first;
}

static void storage(Parser *p, Binding *b, Text init) {
  Kind *t = b->type;
  emit(p, fmt(p, "const %s:{v:%s}={v:%s};\n", b->id, t->normalized, init));
}

static void declarations(Parser *p) {
  while (at(p, "var") || at(p, "type") || at(p, "const")) {
    Text section = name(p);
    do {
      if (eq(section, "var")) {
        Binding *vars = group(p);
        Text init = vars->type->initial;
        if (take(p, "=") || take(p, ":=")) {
          if (vars->next) {
            fail(p, "expected single scalar initializer");
          }
          Value v = expected_value(p, vars->type);
          check(p, vars->type, v.type);
          init = aggregate_copy(p, v);
        }
        for (Binding *b = vars; b; b = b->next) {
          storage(p, b, init);
        }
      } else {
        Binding *b = declare(p, name(p));
        if (eq(section, "type")) {
          need(p, "=");
          b->alias = 1;
          b->type = type(p);
        } else {
          if (take(p, ":")) {
            b->type = type(p);
          }
          need(p, "=");
          Value v = expected_value(p, b->type);
          if (b->type) {
            check(p, b->type, v.type);
          } else {
            b->type = v.type;
          }
          b->readonly = 1;
          b->constant = v.code;
          storage(p, b, aggregate_copy(p, v));
        }
      }
      need(p, ";");
    } while (p->tok->kind == TOK_NAME && !at(p, "begin") && !at(p, "function") &&
             !at(p, "procedure") && !at(p, "const") && !at(p, "var") && !at(p, "type"));
  }
}

#include "routines.h"
#include "registrations.h"

static Node *pascalscript_parse(Frontend *frontend, Source *source, const char **files,
                                size_t file_count, int entry) {
  (void)frontend, (void)files, (void)file_count, (void)entry;
  size_t count;
  Source *output = source_alloc(source->arena, sizeof *output);
  *output = (Source){source->path, NULL, 0, source->arena};
  Parser state = {.src = source, .output = output, .tok = ps_lex(source, &count)};
  Parser *p = &state;
  Registration *callbacks = registrations(p, count);
  p->bindings = ps_bindings_load(source);
  host_types(p);
  emit(p, "import {print as $print} from 'ziran';\n");
  if (take(p, "program")) {
    name(p);
    need(p, ";");
  }
  declarations(p);
  while (at(p, "function") || at(p, "procedure")) {
    routine(p);
    declarations(p);
  }
  for (Binding *b = p->names; b; b = b->outer) {
    if (b->forward) {
      fail(p, fmt(p, "unresolved forward declaration %s", b->name));
    }
  }
  int standalone = take(p, "begin");
  if (standalone) {
    emit(p, "function $main():void{\n");
    sequence(p, "end");
    emit(p, "}\n$main();\n");
    if (!take(p, ".")) {
      take(p, ";");
    }
  }
  dispatchers(p, callbacks);
  host_events(p, standalone);
  builtin_helpers(p);
  if (p->tok->kind != TOK_END) {
    fail(p, "unexpected text after end");
  }
  if (p->division) {
    emit(p, "function $quot(a:number,b:number,m:number):number{if(b===0)throw "
            "'division by zero';return m===2?a/b:m===1?a%b:Math.trunc(a/b);}");
  }
  emit(p, "function $index(i:number,l:number,n:number):number{if(i<l||i>=l+n)throw "
          "'array index out of range';return i-l;}");
  aggregate_finish(p);
  output->length = p->used;
  return source_parse(output, 0);
}

const Language pascalscript_language = {.parse = pascalscript_parse};
