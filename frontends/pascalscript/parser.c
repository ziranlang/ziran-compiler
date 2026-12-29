/* Pascal Script syntax and lexical scopes are resolved here. As in the Kotlin
 * frontend, the normalized program exists only in the compiler arena. */
#include "parser.h"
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
  Text name, id;
  Kind *type;
  Binding *outer, *params, *next;
  int routine, readonly, reference, alias;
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
  PsToken *tok;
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

static void check(Parser *p, Kind *expected, Kind *actual) {
  if (expected != actual && !(expected == &real && actual == &integer)) {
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

static Value indexed(Parser *p, Value v) {
  while (take(p, "[")) {
    Value idx = expression(p, 1);
    check(p, &integer, idx.type);
    need(p, "]");
    if (v.type == &string) {
      v = value(&string, fmt(p, "%s[(%s)-1]", v.code, idx.code));
      continue;
    }
    if (!v.type->element) {
      fail(p, "expected array");
    }
    Text box =
        fmt(p, "%s[$index(%s,%d,%d)]", v.code, idx.code, v.type->low, v.type->count);
    v = (Value){v.type->element, fmt(p, "%s.v", box), v.box ? box : NULL};
  }
  return v;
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
    Value x = expression(p, 1);
    check(p, a->type, x.type);
    if (a->reference && (!x.box || x.type != a->type)) {
      fail(p, "var argument requires a writable variable of the declared type");
    }
    args = fmt(p, "%s%s%s", args, a == b->params ? "" : ",",
               a->reference ? x.box : fmt(p, "{v:%s}", x.code));
  }
  if (parens) {
    need(p, ")");
  }
  return value(b->type, fmt(p, "%s(%s)", b->id, args));
}

static Value builtin(Parser *p, Text n) {
  need(p, "(");
  Value a = expression(p, 1);
  need(p, ")");
  if (eq(n, "length") && (a.type == &string || a.type->element)) {
    return value(&integer, fmt(p, "(%s).length", a.code));
  }
  if (eq(n, "inttostr") && a.type == &integer) {
    return value(&string, fmt(p, "String(%s)", a.code));
  }
  if (eq(n, "abs") && numeric(a.type)) {
    return value(a.type, fmt(p, "Math.abs(%s)", a.code));
  }
  if (eq(n, "trunc") && numeric(a.type)) {
    return value(&integer, fmt(p, "Math.trunc(%s)", a.code));
  }
  if (eq(n, "ord") && a.type == &boolean) {
    return value(&integer, fmt(p, "(%s?1:0)", a.code));
  }
  if ((eq(n, "high") || eq(n, "low")) && a.type->element) {
    return value(&integer,
                 fmt(p, "%d", a.type->low + (eq(n, "high") ? a.type->count - 1 : 0)));
  }
  fail(p, fmt(p, "unknown function or invalid argument to %s", n));
}

static void missing(Parser *p, Text identifier) {
  if (at(p, ".")) {
    fail(p, fmt(p, "host binding required for %s", identifier));
  }
  fail(p, fmt(p, "unknown identifier %s", identifier));
}

static Value primary(Parser *p) {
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
    return value(floating ? &real : &integer, fmt(p, "%.17g", t->number));
  }
  if (t->kind == TOK_STRING) {
    char *out = source_alloc(p->src->arena, 4 * t->text_length + 3), *q = out;
    *q++ = '"';
    for (size_t i = 0; i < t->text_length; i++) {
      unsigned char c = t->text[i];
      if (c < 32 || c == '"' || c == '\\') {
        snprintf(q, 5, "\\x%02x", c);
        q += 4;
      } else {
        *q++ = c;
      }
    }
    *q++ = '"';
    *q = 0;
    p->tok++;
    return value(&string, out);
  }
  Text n = name(p);
  Binding *b = find(p, n);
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
    {"shr", ">>", 3},  {NULL, NULL, 0}};

static Value expression(Parser *p, int min) {
  enter(p);
  Value a = indexed(p, primary(p));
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
    if (o->rank == 1) {
      if (a.type->element ||
          (!(numeric(a.type) && numeric(b.type)) && a.type != b.type)) {
        fail(p, "incompatible comparison");
      }
      type = &boolean;
    } else if (eq(op, "+") && a.type == &string) {
      check(p, &string, b.type);
    } else if (a.type == &boolean && (eq(op, "&") || eq(op, "|") || eq(op, "^"))) {
      check(p, &boolean, b.type);
      op = eq(op, "&") ? "&&" : eq(op, "|") ? "||" : "!==";
    } else if (eq(op, "+") || eq(op, "-") || eq(op, "*") || eq(op, "/")) {
      if (!numeric(a.type) || !numeric(b.type)) {
        fail(p, "expected numeric operands");
      }
      if (a.type == &real || b.type == &real || eq(op, "/")) {
        type = &real;
      }
    } else {
      check(p, &integer, a.type);
      check(p, &integer, b.type);
      if (eq(op, "div") || eq(op, "mod")) {
        p->division = 1;
        a = value(&integer, fmt(p, "$quot(%s,%s,%s)", a.code, b.code,
                                eq(op, "mod") ? "true" : "false"));
        continue;
      }
    }
    a = value(type, fmt(p, "(%s %s %s)", a.code, op, b.code));
  }
  p->depth--;
  return a;
}

static void sequence(Parser *p, Text end) {
  while (!at(p, end)) {
    if (take(p, ";")) {
      continue;
    }
    statement(p);
    if (!at(p, end)) {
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

static Value writable(Parser *p) {
  Text n = name(p);
  Binding *b = find(p, n);
  if (!b) {
    missing(p, n);
  }
  if (b && b == p->routine && p->result) {
    b = p->result;
  }
  Value v = indexed(p, variable(p, b));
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
      if (a.type->element) {
        fail(p, "cannot print array");
      }
      text = fmt(p, "%s + %s", text, a.code);
    } while (take(p, ","));
    need(p, ")");
  }
  emit(p, fmt(p, "$print(%s);\n", text));
}

static void action(Parser *p) {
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
        Value x = expression(p, 1);
        check(p, p->result->type, x.type);
        need(p, ")");
        emit(p, fmt(p, "return %s;", x.code));
        return;
      }
    }
    emit(p, p->result ? fmt(p, "return %s.v;", p->result->id) : "return;");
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
    if (b && b->routine &&
        !(b == p->routine && p->result && eq(p->tok[1].text, ":="))) {
      p->tok++;
      Value v = call(p, b);
      emit(p, fmt(p, "%s;", v.code));
    } else {
      Value v = writable(p);
      need(p, ":=");
      Value x = expression(p, 1);
      check(p, v.type, x.type);
      if (v.type->element) {
        fail(p, "whole-array assignment unsupported");
      }
      emit(p, fmt(p, "%s=%s;", v.code, x.code));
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

static int bound(Parser *p) {
  int sign = take(p, "-") ? -1 : 1;
  PsToken *t = p->tok;
  if (t->kind != TOK_NUMBER || t->number > 1000000000 || t->number != (int)t->number) {
    fail(p, "expected integer array bound");
  }
  p->tok++;
  return sign * (int)t->number;
}

static Kind *type(Parser *p) {
  if (take(p, "array")) {
    need(p, "[");
    int lo = bound(p);
    need(p, "..");
    int hi = bound(p);
    need(p, "]");
    need(p, "of");
    if (hi < lo || hi - lo >= 1000000) {
      fail(p, "invalid array bounds");
    }
    enter(p);
    Kind *e = type(p);
    p->depth--;
    if (e->element) {
      fail(p, "nested arrays unsupported");
    }
    Kind *t = source_alloc(p->src->arena, sizeof *t);
    *t = (Kind){"array", fmt(p, "{v:%s}[]", e->normalized), "[]", e, lo, hi - lo + 1};
    return t;
  }
  Text n = name(p);
  Binding *b = find(p, n);
  if (b && b->alias && b->type) {
    return b->type;
  }
  if (eq(n, "integer") || eq(n, "longint") || eq(n, "byte") || eq(n, "word") ||
      eq(n, "smallint") || eq(n, "cardinal")) {
    return &integer;
  }
  if (eq(n, "single") || eq(n, "real") || eq(n, "double") || eq(n, "extended")) {
    return &real;
  }
  if (eq(n, "boolean")) {
    return &boolean;
  }
  if (eq(n, "string") || eq(n, "ansistring") || eq(n, "widestring")) {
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
  if (t->element) {
    emit(p, fmt(p, "for(let $i=0;$i<%d;$i++)%s.v.push({v:%s});", t->count, b->id,
                t->element->initial));
  }
}

static void declarations(Parser *p) {
  while (at(p, "var") || at(p, "type") || at(p, "const")) {
    Text section = name(p);
    do {
      if (eq(section, "var")) {
        Binding *vars = group(p);
        Text init = vars->type->initial;
        if (take(p, "=") || take(p, ":=")) {
          if (vars->next || vars->type->element) {
            fail(p, "expected single scalar initializer");
          }
          Value v = expression(p, 1);
          check(p, vars->type, v.type);
          init = v.code;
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
          Value v = expression(p, 1);
          if (b->type) {
            check(p, b->type, v.type);
          } else {
            b->type = v.type;
          }
          b->readonly = 1;
          storage(p, b, v.code);
        }
      }
      need(p, ";");
    } while (p->tok->kind == TOK_NAME && !at(p, "begin") && !at(p, "function") &&
             !at(p, "procedure") && !at(p, "const") && !at(p, "var") && !at(p, "type"));
  }
}

static void routine(Parser *p) {
  int function = take(p, "function");
  if (!function) {
    need(p, "procedure");
  }
  Binding *r = declare(p, name(p));
  p->scope = p->routine = r;
  r->routine = 1;
  emit(p, fmt(p, "function %s(", r->id));
  Binding **tail = &r->params;
  if (take(p, "(") && !take(p, ")")) {
    do {
      int readonly = take(p, "const"),
          ref = !readonly && (take(p, "var") || take(p, "out"));
      Binding *args = group(p);
      for (Binding *a = args; a; a = a->next) {
        if (a->type->element && !readonly && !ref) {
          fail(p, "array parameter requires const or var");
        }
        a->readonly = readonly;
        a->reference = ref;
        emit(p,
             fmt(p, "%s%s:{v:%s}", r->params ? "," : "", a->id, a->type->normalized));
        *tail = a;
        tail = &a->next;
      }
    } while (take(p, ";"));
    need(p, ")");
  }
  if (function) {
    need(p, ":");
    r->type = type(p);
  } else {
    r->type = &nothing;
  }
  need(p, ";");
  emit(p, fmt(p, "):%s{\n", r->type->normalized));
  if (function) {
    p->result = declare(p, "result");
    p->result->type = r->type;
    storage(p, p->result, r->type->initial);
  }
  declarations(p);
  need(p, "begin");
  sequence(p, "end");
  need(p, ";");
  if (function) {
    emit(p, fmt(p, "return %s.v;", p->result->id));
  }
  emit(p, "}\n");
  p->names = r;
  p->scope = p->routine = p->result = NULL;
}

Node *pascalscript_parse(Source *source) {
  size_t count;
  Source *output = source_alloc(source->arena, sizeof *output);
  *output = (Source){source->path, NULL, 0, source->arena};
  Parser state = {.src = source, .output = output, .tok = ps_lex(source, &count)};
  Parser *p = &state;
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
  if (p->tok->kind == TOK_END && p->names) {
    fail(p, "standalone program requires a begin/end body to invoke event handlers");
  }
  need(p, "begin");
  emit(p, "function $main():void{\n");
  sequence(p, "end");
  emit(p, "}\n$main();\n");
  if (!take(p, ".")) {
    take(p, ";");
  }
  if (p->tok->kind != TOK_END) {
    fail(p, "unexpected text after end");
  }
  if (p->division) {
    emit(p, "function $quot(a:number,b:number,m:boolean):number{if(b===0)throw "
            "'division by zero';return m?a%b:Math.trunc(a/b);}");
  }
  emit(p, "function $index(i:number,l:number,n:number):number{if(i<l||i>=l+n)throw "
          "'array index out of range';return i-l;}");
  output->length = p->used;
  return source_parse(output, 0);
}
