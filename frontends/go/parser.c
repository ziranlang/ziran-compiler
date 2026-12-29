/* Normalize Go into the shared compiler tree in the source arena. */
#include "parser.h"
#include "../../core/language.h"
#include "../../../platform/files.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const char *Text;
typedef struct GoToken GoToken;

struct GoToken {
  Text text;
  size_t offset;
  unsigned line;
  GoToken *next;
};

typedef struct {
  Source *src, *out;
  GoToken *tok;
  size_t capacity;
  unsigned depth, loops, switches;
  struct GoType *types, *generics;
  struct Method *methods;
  unsigned serial;
  Text printer, label, initializers;
  struct GoImport *imports;
  int channels, floating, collections;
  Text indexed, container, key;
  struct NumericBinding *numbers, *scope_start;
  unsigned libraries;
  unsigned char *adapters;
  int main, printed, results, frames, runtime, profile_records;
  unsigned pc;
} Parser;

static int same(Text a, Text b) {
  return !strcmp(a, b);
}

static Text format(Parser *p, Text pattern, ...) {
  va_list ap;
  va_start(ap, pattern);
  int n = vsnprintf(NULL, 0, pattern, ap);
  va_end(ap);
  if (n < 0) {
    source_error(p->src, 0, "Go: formatting error");
  }
  char *s = source_alloc(p->src->arena, (size_t)n + 1);
  va_start(ap, pattern);
  vsnprintf(s, (size_t)n + 1, pattern, ap);
  va_end(ap);
  return s;
}

static void emit(Parser *p, Text text) {
  Source *s = p->out;
  size_t n = strlen(text), size = s->length + n + 1;
  if (size > p->capacity) {
    p->capacity = size * 2 + 512;
    char *buf = source_alloc(s->arena, p->capacity);
    if (s->length) {
      memcpy(buf, s->text, s->length);
    }
    s->text = buf;
  }
  memcpy((char *)s->text + s->length, text, n + 1);
  s->length += n;
}

static _Noreturn void fail(Parser *p, Text why) {
  source_error(p->src, p->tok->offset, "Go: %s", why);
}

static int letter(unsigned char c) {
  return isalpha(c) || c == '_' || c >= 128;
}

static int word(Text s, Text list) {
  size_t n = strlen(s);
  while (*list) {
    size_t k = strcspn(list, " ");
    if (k == n && !strncmp(list, s, k)) {
      return 1;
    }
    list += k;
    if (*list) {
      list++;
    }
  }
  return 0;
}

static int keyword(Text s) {
  return word(
      s,
      "break default func interface select case defer go map struct chan else goto "
      "package switch const fallthrough if range type continue for import return var");
}

static GoToken *lex(Source *src) {
  Text s = src->text;
  size_t n = src->length, i = 0;
  GoToken head = {0}, *last = &head;
  size_t counted = 0;
  unsigned line = 1;
  int semi = 0;
  while (1) {
    size_t start = i;
    unsigned char c = i < n ? s[i] : 0;
    int newline = i == n || c == '\n';
    if (i < n && c == '/' && i + 1 < n && s[i + 1] == '/') {
      while (i < n && s[i] != '\n') {
        i++;
      }
      continue;
    }
    if (i < n && c == '/' && i + 1 < n && s[i + 1] == '*') {
      i += 2;
      while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) {
        if (s[i++] == '\n') {
          newline = 1;
        }
      }
      if (i + 1 >= n) {
        source_error(src, start, "Go: unclosed comment");
      }
      i += 2;
      if (!newline) {
        continue;
      }
    } else if (i < n && isspace(c)) {
      i++;
      if (!newline) {
        continue;
      }
    }
    GoToken *t = source_alloc(src->arena, sizeof *t);
    while (counted < start) {
      line += s[counted++] == '\n';
    }
    *t = (GoToken){.offset = start, .line = line};
    if (newline) {
      if (!semi) {
        if (start < n) {
          continue;
        }
        t->text = "";
        last->next = t;
        return head.next;
      }
      t->text = ";";
      semi = 0;
    } else {
      i++;
      semi = 0;
      if (letter(c)) {
        while (i < n && (letter(s[i]) || isdigit((unsigned char)s[i]))) {
          i++;
        }
      } else if (isdigit(c) || (c == '.' && i < n && isdigit((unsigned char)s[i]))) {
        while (i < n && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '.' ||
                         ((s[i] == '-' || s[i] == '+') &&
                          strchr(c == '0' && strchr("xX", s[start + 1]) ? "pP" : "eE",
                                 s[i - 1])))) {
          i++;
        }
        semi = 1;
      } else if (c == '"' || c == '\'' || c == '`') {
        while (i < n && s[i] != c) {
          if (c != '`') {
            if (s[i] == '\n') {
              break;
            }
            if (s[i] == '\\') {
              i++;
            }
          }
          i++;
        }
        if (i >= n || s[i] != c) {
          source_error(src, start, "Go: unterminated literal");
        }
        i++;
        semi = 1;
      } else {
        if (!c || !strchr("+-*/%&|^<>=!~()[]{}.,;:", c)) {
          source_error(src, start, "Go: invalid character");
        }
        if (c == '.' && i + 1 < n && s[i] == '.' && s[i + 1] == '.') {
          i += 2;
        } else if (i < n && ((s[i] == '=' && strchr("+-*/%&|^<>=!:", c)) ||
                             (s[i] == c && strchr("+-&|<>", c)) ||
                             (c == '&' && s[i] == '^') || (c == '<' && s[i] == '-'))) {
          i++;
        }
      }
      t->text = source_text(src->arena, s + start, i - start);
      semi = semi || (letter(c) && !keyword(t->text)) ||
             word(t->text, "break continue fallthrough return ++ -- ) ] }");
    }
    last->next = t;
    last = t;
  }
}

static int at(Parser *p, Text s) {
  return same(p->tok->text, s);
}

static Text pop(Parser *p) {
  GoToken *t = p->tok;
  if (!t->next) {
    fail(p, "unexpected end of file");
  }
  p->tok = t->next;
  return t->text;
}

static int take(Parser *p, Text s) {
  if (!at(p, s)) {
    return 0;
  }
  pop(p);
  return 1;
}

static void need(Parser *p, Text s) {
  if (!take(p, s)) {
    fail(p, format(p, "expected '%s'", s));
  }
}

static Text name(Parser *p) {
  Text s = p->tok->text;
  if (!letter(*s) || keyword(s)) {
    fail(p, "expected identifier");
  }
  return pop(p);
}

static Text id(Parser *p) {
  return format(p, "$go_%s", name(p));
}

static void enter(Parser *p) {
  if (++p->depth > 256) {
    fail(p, "nesting limit exceeded");
  }
}

static int precedence(Text s) {
  if (same(s, "||")) {
    return 1;
  }
  if (same(s, "&&")) {
    return 2;
  }
  if (word(s, "== != < <= > >=")) {
    return 3;
  }
  if (word(s, "+ - | ^")) {
    return 4;
  }
  if (word(s, "* / % << >> & &^")) {
    return 5;
  }
  return 0;
}

static Text expression(Parser *p, int min);

static Text arguments(Parser *p) {
  need(p, "(");
  Text args = "";
  while (!at(p, ")")) {
    Text v = expression(p, 1);
    args = format(p, "%s%s%s", args, *args ? "," : "", v);
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, ")");
  return args;
}

#include "literals.h"
#include "aggregates.h"
#include "library.h"
#include "imports.h"
#include "numbers.h"

static Text function_literal(Parser *p);

static Text primary(Parser *p) {
  GoImport *lib = imported(p, p->tok->text);
  if (lib && same(p->tok->next->text, ".")) {
    return library_call(p, lib);
  }

  if (at(p, "[") && same(p->tok->next->text, "]") &&
      same(p->tok->next->next->text, "byte") &&
      same(p->tok->next->next->next->text, "(")) {
    pop(p);
    pop(p);
    pop(p);
    p->libraries |= BYTES;
    p->collections = 1;
    return format(p, "$bytes(%s)", arguments(p));
  }
  if (take(p, "string")) {
    p->libraries |= BYTES;
    p->collections = 1;
    return format(p, "$string(%s)", arguments(p));
  }
  if (take(p, "recover")) {
    need(p, "(");
    need(p, ")");
    return "$recover()";
  }
  if (take(p, "panic")) {
    return format(p, "$panic(%s)", arguments(p));
  }
  if (take(p, "nil")) {
    return "({nilFlag:true})";
  }
  if (take(p, "new")) {
    need(p, "(");
    Text value = zero_value(p, type(p));
    need(p, ")");
    p->libraries |= POINTERS;
    return format(p, "$pointer({value:%s})", value);
  }
  if (take(p, "make")) {
    need(p, "(");
    if (at(p, "[") || at(p, "map")) {
      return make_collection(p);
    }
    need(p, "chan");
    type(p);
    need(p, ",");
    Text cap = expression(p, 1);
    need(p, ")");
    p->channels = 1;
    return format(p, "$make(%s)", cap);
  }
  if (take(p, "<-")) {
    p->channels = 1;
    return format(p, "$recv(%s)", expression(p, 6));
  }

  if (take(p, "func")) {
    return function_literal(p);
  }
  if (take(p, "&")) {
    Text ref = id(p);
    return format(p, "({get:()=>%s,set:(v:any)=>{%s=v;}})", ref, ref);
  }
  if (take(p, "*")) {
    return format(p, "%s.get()", id(p));
  }
  if ((at(p, "imag") || at(p, "real")) && same(p->tok->next->text, "(")) {
    Text part = pop(p);
    need(p, "(");
    Text v = expression(p, 1);
    need(p, ")");
    return format(p, "(%s).%s", v, part);
  }

  Text s = p->tok->text;
  if (take(p, "(")) {
    Text e = expression(p, 1);
    need(p, ")");
    return format(p, "(%s)", e);
  }
  if (word(s, "+ - ! ^")) {
    pop(p);
    return format(p, "(%s%s)", same(s, "^") ? "~" : s, expression(p, 6));
  }
  if (*s == '"' || *s == '`') {
    return string_literal(p, pop(p));
  }
  if (*s == 39) {
    return rune(p, pop(p) + 1);
  }
  if (word(s, "true false")) {
    return pop(p);
  }
  if (isdigit((unsigned char)*s) || *s == '.') {
    size_t n = strlen(s);
    if (s[n - 1] == 'i') {
      pop(p);
      Text v = number(p, source_text(p->src->arena, s, n - 1));
      return format(p, "({real:0,imag:%s})", v);
    }
    return number(p, pop(p));
  }
  if (take(p, "float64")) {
    need(p, "(");
    Text value = expression(p, 1);
    need(p, ")");
    return format(p, "(%s)", value);
  }
  if (take(p, "int") || take(p, "int64") || take(p, "uintptr") || take(p, "uint64") ||
      take(p, "rune")) {
    need(p, "(");
    Text v = expression(p, 1);
    need(p, ")");
    return format(p, "Math.trunc(%s)", v);
  }
  GoType *named = lookup_type(p, s);
  if (at(p, "[") || at(p, "map") ||
      (named && named->record && same(p->tok->next->text, "{"))) {
    return composite(p);
  }
  if (named && same(p->tok->next->text, ".")) {
    pop(p);
    need(p, ".");
    return format(p, "$method_%s%s", s, id(p));
  }
  if (named && same(named->code, "number")) {
    pop(p);
    need(p, "(");
    Text v = expression(p, 1);
    need(p, ")");
    return v;
  }
  if (take(p, "clear")) {
    p->collections = 1;
    return format(p, "$clear(%s)", arguments(p));
  }
  if (take(p, "append")) {
    return append_call(p);
  }
  if (at(p, "copy") || at(p, "delete")) {
    p->collections = 1;
    Text f = same(pop(p), "copy") ? "$copy" : "$remove";
    return format(p, "%s(%s)", f, arguments(p));
  }
  if (at(p, "cap") || at(p, "len")) {
    Text field = same(pop(p), "cap") ? "capacity" : "length";
    need(p, "(");
    Text v = expression(p, 1);
    need(p, ")");
    if (same(field, "length")) {
      p->libraries |= UTF;
      return format(p, "$byteLen(%s)", v);
    }
    return format(p, "(%s).%s", v, field);
  }
  Text ref = id(p);
  for (GoType *t = p->generics; t; t = t->next) {
    if (same(t->name, ref) && take(p, "[")) {
      Text arg = type(p);
      if (!same(arg, t->code)) {
        fail(p, "type argument violates constraint");
      }
      take(p, ",");
      need(p, "]");
      break;
    }
  }
  if (at(p, "(")) {
    return format(p, "%s(%s)", ref, arguments(p));
  }
  return ref;
}

static Text expression(Parser *p, int min) {
  enter(p);
  GoToken *first = p->tok;
  Text operand = primary(p);
  int floating = floating_operand(p, first, p->floating);
  Text a = postfix(p, operand);
  while (precedence(p->tok->text) >= min) {
    Text op = pop(p);
    if (word(op, "== !=") && take(p, "nil")) {
      a = format(p, "(%s(%s).nilFlag===true)", same(op, "!=") ? "!" : "", a);
      floating = 0;
      continue;
    }
    Text b = expression(p, precedence(op) + 1);
    floating = precedence(op) > 3 && (floating || p->floating);
    if (same(op, "%") && floating) {
      fail(p, "remainder requires integers");
    }
    if (word(op, "/ %") && !floating) {
      a = format(p, "$quot(%s,%s,%s)", a, b, same(op, "%") ? "true" : "false");
    } else if (same(op, "&^")) {
      a = format(p, "(%s & ~%s)", a, b);
    } else {
      a = format(p, "(%s %s %s)", a,
                 same(op, "==")   ? "==="
                 : same(op, "!=") ? "!=="
                                  : op,
                 b);
    }
  }
  p->floating = floating;
  p->depth--;
  return a;
}

static Text declaration(Parser *p, int constant) {
  Text target = id(p);
  int floating = at(p, "float64");
  Text zero = NULL, kind = NULL;
  if (at(p, "map")) {
    p->collections = 1;
    kind = "any";
    zero = format(p, "$nil($dict([],%s,0))", map_zero(p));
  } else if (take(p, "[")) {
    p->collections = 1;
    kind = "any";
    Text n = at(p, "]") ? NULL : expression(p, 1);
    need(p, "]");
    Text z = zero_value(p, type(p));
    zero = n ? format(p, "$array([],%s,null,%s)", n, z)
             : format(p, "$nil($array([],0,0,%s))", z);
  } else if (!at(p, "=")) {
    GoImport *pkg = imported(p, p->tok->text);
    if (pkg && same(pkg->path, "sync") && same(p->tok->next->text, ".") &&
        same(p->tok->next->next->text, "Mutex")) {
      p->channels = 1;
      p->libraries |= SYNC;
      zero = "$mutex()";
    }
    if (pkg && same(pkg->path, "os") && same(p->tok->next->text, ".") &&
        same(p->tok->next->next->text, "ProcAttr")) {
      zero = "({$go_Dir:''})";
    }
    if (pkg && same(pkg->path, "runtime") && same(p->tok->next->text, ".") &&
        same(p->tok->next->next->text, "MemStats")) {
      zero = "({} as any)";
    }
    GoType *record = lookup_type(p, p->tok->text);
    if (record && record->record) {
      zero = format(p, "({$kind:'%s'} as any)", record->name);
    }
    if (at(p, "error")) {
      zero = "({nilFlag:true})";
    }
    kind = type(p);
  }

  Text init;
  if (take(p, "=")) {
    init = zero && take(p, "nil") ? zero : expression(p, 1);
  } else if (constant) {
    fail(p, "constant needs a value");
  } else {
    init = zero                    ? zero
           : same(kind, "number")  ? "0"
           : same(kind, "boolean") ? "false"
                                   : "\"\"";
  }
  numeric_bind(p, target, kind ? floating : p->floating);
  return format(p, "%s %s%s%s=%s", constant ? "const" : "let", target, kind ? ":" : "",
                kind ? kind : "", init);
}

/* Evaluate all right-hand operands before the first assignment. */
static Text result_list(Parser *p, int count, int *floating) {
  Text first = expression(p, 1);
  if (floating) {
    floating[0] = p->floating;
  }
  if (!at(p, ",")) {
    if (count == 2 && first == p->indexed) {
      return format(p, "$lookup(%s,%s)", p->container, p->key);
    }
    return first;
  }
  Text args = first;
  int n = 1;
  while (take(p, ",")) {
    if (n >= count) {
      fail(p, "too many values");
    }
    Text next = expression(p, 1);
    if (floating) {
      floating[n] = p->floating;
    }
    args = format(p, "%s,%s", args, next);
    n++;
  }
  if (n != count) {
    fail(p, "too few values");
  }
  return format(p, "[%s]", args);
}

static Text parallel_assignment(Parser *p, Text first) {
  Text targets[128];
  int indexed[128] = {0}, floating[128] = {0};
  int n = 0;
  unsigned k = ++p->serial;
  Text setup = "", target = first;
  for (;;) {
    if (n == 128) {
      fail(p, "too many targets");
    }
    /* Evaluate the containers and indices once, before any RHS or store.
     * In i, s[i] = 1, x the second destination still uses the old i. */
    if (target == p->indexed) {
      indexed[n] = 1;
      setup = format(p, "%sconst $base%u_%d=%s;const $key%u_%d=%s;", setup, k, n,
                     p->container, k, n, p->key);
    }
    targets[n++] = target;
    if (!take(p, ",")) {
      break;
    }
    Text base = id(p);
    target = postfix(p, base);
    if (target != base && target != p->indexed) {
      fail(p, "expected identifier or index in multiple assignment");
    }
  }
  int declare = take(p, ":=");
  if (!declare) {
    need(p, "=");
  }
  Text rhs = result_list(p, n, floating);
  Text t = format(p, "%sconst $tuple%u=%s;", setup, k, rhs);
  for (int i = 0; i < n; i++) {
    if (indexed[i]) {
      if (declare) {
        fail(p, "expected identifier in short declaration");
      }
      t = format(p, "%s$store($base%u_%d,$key%u_%d,$tuple%u[%d]);", t, k, i, k, i, k,
                 i);
      continue;
    }
    if (same(targets[i], "$go__")) {
      continue;
    }
    int fresh = declare;
    for (NumericBinding *b = p->numbers; fresh && b && b != p->scope_start;
         b = b->outer) {
      if (same(b->id, targets[i])) {
        fresh = 0;
      }
    }
    if (fresh) {
      numeric_bind(p, targets[i], floating[i]);
    }
    t = format(p, "%s%s%s=$tuple%u[%d];", t, fresh ? "let " : "", targets[i], k, i);
  }
  return t;
}

static Text simple(Parser *p) {
  if (take(p, "*")) {
    Text ptr = id(p);
    Text op = pop(p);
    if (!word(op, "= += -= *=")) {
      fail(p, "unsupported pointer assignment");
    }
    Text v = expression(p, 1);
    if (!same(op, "=")) {
      v = format(p, "%s.get()%c(%s)", ptr, *op, v);
    }
    return format(p, "%s.set(%s)", ptr, v);
  }

  if (p->printer && at(p, p->printer) && same(p->tok->next->text, ".") &&
      same(p->tok->next->next->text, "Println")) {
    pop(p);
    need(p, ".");
    need(p, "Println");
    p->printed = 1;
    Text args = arguments(p);
    return format(p, "$print(%s)", *args ? args : "\"\"");
  }
  Text lhs = expression(p, 1);
  if (lhs == p->indexed && word(p->tok->text, "= += -= *= ++ --")) {
    Text obj = p->container, key = p->key, op = pop(p);
    Text v = word(op, "++ --") ? "1" : expression(p, 1);
    if (same(op, "=")) {
      return format(p, "$store(%s,%s,%s)", obj, key, v);
    }
    return format(
        p, "(($s:any,$k:any,$v:any)=>{$store($s,$k,$read($s,$k)%c$v);})(%s,%s,%s)", *op,
        obj, key, v);
  }
  if (at(p, ",")) {
    return parallel_assignment(p, lhs);
  }
  if (take(p, "<-")) {
    p->channels = 1;
    return format(p, "$send(%s,%s)", lhs, expression(p, 1));
  }
  if (take(p, ":=")) {
    Text rhs = expression(p, 1);
    numeric_bind(p, lhs, p->floating);
    return format(p, "let %s=%s", lhs, rhs);
  }
  if (at(p, "++") || at(p, "--")) {
    return format(p, "%s%s", lhs, pop(p));
  }
  if (at(p, "/=") || at(p, "%=")) {
    int rem = same(pop(p), "%=");
    int floating = p->floating;
    Text rhs = expression(p, 1);
    if (floating && !rem) {
      return format(p, "%s/=%s", lhs, rhs);
    }
    if (floating || p->floating) {
      fail(p, "expected integer operands");
    }
    return format(p, "%s=$quot(%s,%s,%s)", lhs, lhs, rhs, rem ? "true" : "false");
  }
  if (word(p->tok->text, "= += -= *= |= &= ^=")) {
    Text op = pop(p);
    return format(p, "%s%s%s", lhs, op, expression(p, 1));
  }
  return lhs;
}

static void block(Parser *p);

static void statement(Parser *p);
#include "control.h"

/* Each Go clause is a lexical block. Only explicit fallthrough crosses
 * the boundary into the following clause. */
static void expression_switch(Parser *p) {
  emit(p, "{");
  Text tag = at(p, "{") ? "true" : simple(p);
  if (take(p, ";")) {
    emit(p, format(p, "%s;", tag));
    tag = at(p, "{") ? "true" : expression(p, 1);
  }
  need(p, "{");
  emit(p, format(p, "switch(%s){", tag));
  p->switches++;
  int seen_default = 0;
  while (!take(p, "}")) {
    if (take(p, "default")) {
      if (seen_default) {
        fail(p, "duplicate default");
      }
      seen_default = 1;
      emit(p, "default:");
    } else {
      need(p, "case");
      do {
        emit(p, format(p, "case %s:", expression(p, 1)));
      } while (take(p, ","));
    }
    need(p, ":");
    emit(p, "{");
    int fall = 0;
    while (!at(p, "case") && !at(p, "default") && !at(p, "}")) {
      if (take(p, ";")) {
        continue;
      }
      if (fall) {
        fail(p, "fallthrough must end a clause");
      }
      if (take(p, "fallthrough")) {
        fall = 1;
      } else {
        statement(p);
      }
      if (!at(p, "}")) {
        need(p, ";");
      }
    }
    if (fall && at(p, "}")) {
      fail(p, "fallthrough in final clause");
    }
    emit(p, fall ? "}" : "break;}");
  }
  p->switches--;
  emit(p, "}}\n");
}

static void statement(Parser *p) {
  enter(p);
  if (p->frames) {
    emit(p, format(p, "$location(%u,%u);", ++p->pc, p->tok->line));
  }
  NumericBinding *scope = p->numbers;
  int scoped = at(p, "if") || at(p, "for") || at(p, "switch");
  if (take(p, "switch")) {
    if (type_guard(p->tok)) {
      type_switch(p);
    } else {
      expression_switch(p);
    }
  } else if (take(p, "select")) {
    select_receive(p);
  } else if (take(p, "go")) {
    schedule(p, 0);
  } else if (take(p, "defer")) {
    schedule(p, 1);
  } else if (take(p, "goto")) {
    if (!p->label || p->loops || !same(name(p), p->label)) {
      fail(p, "expected enclosing backward label");
    }
    emit(p, "continue;");
  } else if (take(p, "if")) {
    Text cond = simple(p);
    int init = take(p, ";");
    if (init) {
      emit(p, format(p, "{%s;", cond));
      cond = expression(p, 1);
    }
    emit(p, format(p, "if(%s)", cond));
    block(p);
    if (take(p, "else")) {
      emit(p, "else ");
      if (at(p, "if")) {
        emit(p, "{");
        statement(p);
        emit(p, "}");
      } else {
        block(p);
      }
    }
    if (init) {
      emit(p, "}");
    }
  } else if (take(p, "for")) {
    GoToken *begin = p->tok;
    if (letter(*begin->text) && !keyword(begin->text) &&
        (same(begin->next->text, ",") || same(begin->next->text, ":="))) {
      Text i = id(p), v = take(p, ",") ? id(p) : NULL;
      if (take(p, ":=") && take(p, "range")) {
        p->collections = 1;
        Text collection = expression(p, 1);
        unsigned k = ++p->serial;
        emit(p, format(p,
                       "{const $items%u=%s;const $range%u=$range($items%u);for(let "
                       "$i%u=0;$i%u<$range%u.length;$i%u++){",
                       k, collection, k, k, k, k, k, k));
        emit(p, format(p,
                       "const "
                       "$key%u=$key($range%u,$i%u);if($items%u.dict&&$items%u.keysList."
                       "indexOf($key%u)<0)continue;",
                       k, k, k, k, k, k));
        if (!same(i, "$go__")) {
          emit(p, format(p, "let %s=$key%u;", i, k));
        }
        if (v && !same(v, "$go__")) {
          emit(p,
               format(
                   p,
                   "let "
                   "%s=$items%u.iterator?$items%u.value($i%u):$read($items%u,$key%u);",
                   v, k, k, k, k, k));
        }
        p->loops++;
        block(p);
        p->loops--;
        emit(p, "}}\n");
        p->numbers = scope;
        p->depth--;
        return;
      }
      p->tok = begin;
    }
    Text first = at(p, "{") || at(p, ";") ? "" : simple(p);
    if (take(p, ";")) {
      Text cond = at(p, ";") ? "" : expression(p, 1);
      need(p, ";");
      Text post = at(p, "{") ? "" : simple(p);
      emit(p, format(p, "for(%s;%s;%s)", first, cond, post));
    } else {
      emit(p, format(p, "while(%s)", *first ? first : "true"));
    }
    p->loops++;
    block(p);
    p->loops--;
  } else if (at(p, "{")) {
    block(p);
  } else {
    if (take(p, "return")) {
      emit(p, "return ");
      if (!at(p, ";") && !at(p, "}")) {
        emit(p, result_list(p, p->results, NULL));
      }
    } else if (at(p, "break") || at(p, "continue")) {
      if (!p->loops && (!p->switches || at(p, "continue"))) {
        fail(p, "outside loop");
      }
      emit(p, pop(p));
    } else if (at(p, "var") || at(p, "const")) {
      int constant = same(pop(p), "const");
      emit(p, declaration(p, constant));
    } else {
      emit(p, simple(p));
    }
    emit(p, ";\n");
  }
  if (scoped) {
    p->numbers = scope;
  }
  p->depth--;
}

static void block_body(Parser *p, NumericBinding *start) {
  NumericBinding *scope = p->numbers, *outer_start = p->scope_start;
  p->scope_start = start;
  need(p, "{");
  emit(p, "{\n");
  Text previous = p->label;
  int labeled = 0;
  while (!take(p, "}")) {
    if (letter(*p->tok->text) && !keyword(p->tok->text) &&
        same(p->tok->next->text, ":")) {
      if (labeled || p->loops) {
        fail(p, "unsupported nested label");
      }
      p->label = name(p);
      need(p, ":");
      labeled = 1;
      emit(p, "while(true){");
    }
    if (take(p, ";")) {
      continue;
    }
    statement(p);
    if (!at(p, "}")) {
      need(p, ";");
    }
  }
  if (labeled) {
    emit(p, "break;}");
  }
  p->numbers = scope;
  p->scope_start = outer_start;
  p->label = previous;
  emit(p, "}\n");
}

static void block(Parser *p) {
  block_body(p, p->numbers);
}

static int signature_body(Parser *p, int main, int count, int literal, Text fn) {
  NumericBinding *scope = p->numbers;
  need(p, "(");
  while (!at(p, ")")) {
    if (main) {
      fail(p, "main takes no parameters");
    }
    Text params[128];
    int n = 0;
    do {
      if (n == 128) {
        fail(p, "too many parameters");
      }
      params[n++] = id(p);
    } while (take(p, ","));
    int fp = at(p, "float64");
    Text kind = type(p);
    for (int i = 0; i < n; i++) {
      numeric_bind(p, params[i], fp);
      emit(p, format(p, "%s%s:%s", count++ ? "," : "", params[i], kind));
    }
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, ")");
  int fp = at(p, "float64");
  if (fn) {
    numeric_bind(p, fn, fp);
  }
  if (fn && p->methods && p->methods->function == fn) {
    p->methods->arity = count - 1;
  }
  int previous_results = p->results;
  Text result;
  if (take(p, "(")) {
    p->results = 0;
    while (!at(p, ")")) {
      type(p);
      p->results++;
      if (!take(p, ",")) {
        break;
      }
    }
    need(p, ")");
    result = p->results > 1 ? "any[]" : "any";
  } else {
    p->results = at(p, "{") ? 0 : 1;
    result = p->results ? type(p) : "void";
  }

  if (main && !same(result, "void")) {
    fail(p, "main cannot return a value");
  }
  emit(p, format(p, literal ? "):%s=>" : "):%s", result));
  int deferred = 0, depth = 0;
  for (GoToken *t = p->tok; t; t = t->next) {
    if (same(t->text, "{")) {
      depth++;
    }
    if (same(t->text, "}") && !--depth) {
      break;
    }
    if (same(t->text, "defer")) {
      deferred = 1;
    }
  }
  if (p->frames) {
    char *path = source_alloc(p->src->arena, strlen(p->src->path) * 6 + 1), *end = path;
    for (const unsigned char *c = (const unsigned char *)p->src->path; *c; c++) {
      if (*c < 32 || *c == 39 || *c == 92) {
        end += sprintf(end, "\\u%04x", *c);
      } else {
        *end++ = *c;
      }
    }
    *end = 0;
    Text symbol = fn ? (!strncmp(fn, "$go_", 4) ? fn + 4 : fn) : "func";
    emit(p, format(p, "{$enter('main.%s','%s',%u,%u);try", symbol, path, ++p->pc,
                   p->tok->line));
  }
  if (deferred) {
    emit(p, "{const $deferred:(()=>void)[]=[];let $caught:any=null;try");
  }
  block_body(p, scope);
  if (deferred) {
    emit(p, "catch(e){$caught=e;}finally{$finishDeferred($deferred,$caught);}}");
  }
  p->numbers = scope;
  if (p->frames) {
    emit(p, "finally{$leave();}}");
  }
  p->results = previous_results;
  return fp;
}

static Text function_literal(Parser *p) {
  Parser inner = *p;
  Source out = {.path = p->src->path, .arena = p->src->arena};
  inner.out = &out;
  inner.capacity = 0;
  inner.loops = inner.switches = 0;
  emit(&inner, "((");
  signature_body(&inner, 0, 0, 1, NULL);
  emit(&inner, ")");
  p->tok = inner.tok;
  p->libraries = inner.libraries;
  p->adapters = inner.adapters;
  p->printed = inner.printed;
  p->channels = inner.channels;
  p->collections = inner.collections;
  p->serial = inner.serial;
  p->pc = inner.pc;
  p->profile_records = inner.profile_records;
  return out.text;
}

static void function(Parser *p) {
  Text receiver = NULL, owner = NULL, kind = NULL;
  if (take(p, "(")) {
    receiver = id(p);
    owner = p->tok->text;
    kind = type(p);
    need(p, ")");
  }
  Text fn = id(p);
  int main = !receiver && same(fn, "$go_main");
  if (!receiver && same(fn, "$go_init")) {
    if (!at(p, "(") || !same(p->tok->next->text, ")") ||
        !same(p->tok->next->next->text, "{")) {
      fail(p, "init must have no arguments or results");
    }
    fn = format(p, "$init%u", ++p->serial);
    p->initializers = format(p, "%s%s();", p->initializers, fn);
  }
  if (main) {
    if (p->main) {
      fail(p, "duplicate main");
    }
    p->main = 1;
  }
  GoType *outer = p->types;
  if (take(p, "[")) {
    if (main || receiver) {
      fail(p, "unexpected type parameters");
    }
    Text key = name(p);
    Text constraint = type(p);
    need(p, "]");
    GoType *t = source_alloc(p->src->arena, sizeof *t);
    *t = (GoType){key, constraint, outer, 0};
    p->types = t;
    GoType *g = source_alloc(p->src->arena, sizeof *g);
    *g = (GoType){fn, constraint, p->generics, 0};
    p->generics = g;
  }
  if (receiver) {
    Text method = fn;
    fn = format(p, "$method_%s%s", owner, fn);
    if (at(p, "(")) {
      Method *m = source_alloc(p->src->arena, sizeof *m);
      *m = (Method){owner, method, fn, p->methods, 0};
      p->methods = m;
    }
  }
  emit(p, format(p, "function %s(", fn));
  if (receiver) {
    emit(p, format(p, "%s:%s", receiver, kind));
  }
  int fp = signature_body(p, main, receiver != NULL, 0, fn);
  numeric_bind(p, fn, fp);
  p->types = outer;
}

static void file_imports(Parser *p, Source *src, GoToken *tokens) {
  p->src = src;
  p->tok = tokens;
  need(p, "package");
  need(p, "main");
  need(p, ";");
  imports(p);
}

static void parse_file(Parser *p, Source *src, GoToken *tokens) {
  file_imports(p, src, tokens);
  while (!at(p, "")) {
    if (take(p, "type")) {
      define_type(p);
    } else if (take(p, "func")) {
      function(p);
    } else if (at(p, "const") || at(p, "var")) {
      int constant = same(pop(p), "const");
      emit(p, declaration(p, constant));
      emit(p, ";\n");
    } else {
      fail(p, "expected top-level declaration");
    }
    need(p, ";");
  }
  for (GoImport *i = p->imports; i; i = i->next) {
    if (!i->used && !(same(i->path, "fmt") && p->printed)) {
      fail(p, format(p, "%s imported and not used", i->path));
    }
  }
}

static Node *go_parse(Frontend *frontend, Source *src, const char **paths, size_t count,
                      int entry) {
  (void)entry;
  Source *out = source_alloc(src->arena, sizeof *out);
  *out = (Source){.path = src->path, .arena = src->arena};
  Parser state = {.src = src, .out = out, .initializers = ""}, *p = &state;
  Source *files = source_alloc(src->arena, (count + 1) * sizeof *files);
  files[0] = *src;
  for (size_t i = 1; i <= count; i++) {
    char *path = host_realpath(paths[i - 1]);
    if (!path) {
      zx_error("source does not exist: %s", paths[i - 1]);
    }
    files[i] = (Source){.path = source_text(src->arena, path, strlen(path)),
                        .arena = src->arena};
    free(path);
    for (size_t j = 0; j < i; j++) {
      if (same(files[j].path, files[i].path)) {
        zx_error("duplicate Go source: %s", files[i].path);
      }
    }
    files[i].text = frontend_read_source(frontend, files[i].path, &files[i].length);
  }
  GoToken **tokens = source_alloc(src->arena, (count + 1) * sizeof *tokens);
  for (size_t i = 0; i <= count; i++) {
    tokens[i] = lex(&files[i]);
    collect_results(p, tokens[i]);
    Parser probe = *p;
    file_imports(&probe, &files[i], tokens[i]);
    for (GoImport *item = probe.imports; item; item = item->next) {
      if (same(item->path, "runtime")) {
        p->runtime = 1;
      }
      if (word(item->path, "runtime log")) {
        p->frames = 1;
        p->channels = 1;
      }
    }
  }
  emit(p, "import {print as $print} from 'ziran';\n");
  for (size_t i = 0; i <= count; i++) {
    parse_file(p, &files[i], tokens[i]);
  }
  if (p->runtime) {
    p->libraries |= RUNTIME;
    if (p->profile_records) {
      p->libraries |= PROFILING;
    }
    p->channels = p->collections = 1;
  }
  if (!p->main) {
    fail(p, "missing main function");
  }
  if ((p->libraries & OS_INFO) == OS_INFO || (p->libraries & JSON_IO) == JSON_IO ||
      (p->libraries & STDIO) == STDIO || (p->libraries & SPECIAL) ||
      (p->libraries & CLOCK) == CLOCK) {
    Text root = frontend->compiler_root;
    if (!root || !*root) {
      root = getenv("ZIRAN_ROOT");
    }
    if (!root || !*root) {
      fail(p, "library imports require ZIRAN_ROOT");
    }
    if ((p->libraries & CLOCK) == CLOCK) {
      emit(p, format(p,
                     "import * as $clock from '%s/modules/time/clock.c';\nimport * as "
                     "$civil from '%s/modules/time/instants.c';\n",
                     root, root));
    }
    if ((p->libraries & STDIO) == STDIO) {
      emit(p, format(p, "import * as $stdio from '%s/modules/process/streams.c';\n",
                     root));
    }
    if ((p->libraries & JSON_IO) == JSON_IO) {
      emit(p, format(p, "import * as $json from '%s/modules/json/reader.c';\n", root));
    }
    if (p->runtime) {
      emit(p,
           format(p, "import * as $inspect from '%s/modules/process/inspection.c';\n",
                  root));
    }
    if ((p->libraries & OS_INFO) == OS_INFO) {
      emit(p, format(p, "import * as $system from '%s/modules/process/system.c';\n",
                     root));
    }
    if (p->libraries & SPECIAL) {
      emit(p, format(p, "import * as $math from '%s/modules/math/special.c';\n", root));
    }
  }
  library_helpers(p);
  if (p->collections) {
    collection_helpers(p);
  }
  if (p->channels) {
    channel_helpers(p);
  }
  emit(p, "function $assert(v:any,t:string):any{if(typeof v!==t)throw 'interface "
          "conversion failed';return v;}");
  emit(p, "function $quot(x:number,y:number,rem:boolean):number{if(y===0)throw "
          "'integer divide by zero';return rem?x%y:Math.trunc(x/y);}\n");
  emit(p, "let $pending:any=null;function $panic(value:any):never{throw "
          "{goPanic:true,value:value};}function "
          "$recover():any{if(!$pending||!$pending.goPanic)return {nilFlag:true};const "
          "v=$pending.value;$pending=null;return v;}function "
          "$finishDeferred(stack:any[],err:any):void{const "
          "prev=$pending;$pending=err;while(stack.length){const "
          "f=stack.pop();try{f();}catch(e){$pending=e;}}const "
          "last=$pending;$pending=prev;if(last!==null)throw last;}");
  emit(p, p->initializers);
  emit(p, "$go_main();\n");
  return source_parse(out, 0);
}

const Language go_language = {.parse = go_parse};
