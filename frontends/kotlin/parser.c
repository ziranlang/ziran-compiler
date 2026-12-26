/* Kotlin syntax is normalized in the compiler arena before binding. No host
 * Kotlin compiler, JVM or source text is required to execute the image. */
#include "parser.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef const char *Text;

typedef struct Name {
  Text name;
  struct Name *next;
} Name;

typedef struct {
  Source *src;
  size_t pos, start;
  int newline;
  Text token;
  unsigned depth;
  Name *fields, *locals;
  int ranges, sum, receiver;
  Name *extensions, *getters;
} Parser;

static Text fmt(Parser *p, Text format, ...) {
  va_list a;
  va_start(a, format);
  int n = vsnprintf(NULL, 0, format, a);
  va_end(a);
  if (n < 0) {
    source_error(p->src, p->start, "invalid Kotlin expression");
  }
  char *s = source_alloc(p->src->arena, (size_t)n + 1);
  va_start(a, format);
  vsnprintf(s, (size_t)n + 1, format, a);
  va_end(a);
  return s;
}

static void bind_name(Parser *p, Name **list, Text name) {
  Name *n = source_alloc(p->src->arena, sizeof *n);
  *n = (Name){name, *list};
  *list = n;
}

static int has(Name *list, Text name) {
  for (; list; list = list->next) {
    if (!strcmp(name, list->name)) {
      return 1;
    }
  }
  return 0;
}

static int letter(unsigned char c) {
  return isalpha(c) || c == '_' || c >= 128;
}

static int digit(unsigned char c) {
  return isdigit(c);
}

static Text next(Parser *p) {
  Text old = p->token, s = p->src->text;
  size_t i = p->pos;
  for (;;) {
    while (isspace((unsigned char)s[i])) {
      i++;
    }
    if (!strncmp(s + i, "//", 2)) {
      while (s[i] && s[i] != '\n') {
        i++;
      }
    } else if (!strncmp(s + i, "/*", 2)) {
      unsigned depth = 1;
      i += 2;
      while (depth) {
        if (!s[i]) {
          source_error(p->src, i, "unfinished comment");
        }
        if (!strncmp(s + i, "/*", 2)) {
          depth++;
          i += 2;
        } else if (!strncmp(s + i, "*/", 2)) {
          depth--;
          i += 2;
        } else {
          i++;
        }
      }
    } else {
      break;
    }
  }
  p->newline = memchr(s + p->pos, '\n', i - p->pos) != NULL;
  p->start = i;
  char c = s[i];
  if (c) {
    i++;
  }
  if (c == '`') {
    size_t begin = i;
    while (letter(s[i]) || digit(s[i])) {
      i++;
    }
    if (i == begin || s[i] != '`') {
      source_error(p->src, p->start, "invalid quoted identifier");
    }
    p->token = fmt(p, "_kt_%.*s", (int)(i - begin), s + begin);
    p->pos = i + 1;
    return old;
  } else if (c == '"' && s[i] == '"' && s[i + 1] == '"') {
    i += 2;
    Text end = strstr(s + i, "\"\"\"");
    if (!end) {
      source_error(p->src, p->start, "unfinished raw string");
    }
    i = end - s + 3;
  } else if (letter(c)) {
    while (letter(s[i]) || digit(s[i])) {
      i++;
    }
  } else if (digit(c)) {
    if (c == '0' && strchr("xXbB", s[i]) && s[i]) {
      i++;
      while (isxdigit((unsigned char)s[i]) || s[i] == '_') {
        i++;
      }
    } else {
      while (digit(s[i]) || s[i] == '_') {
        i++;
      }
      if (s[i] == '.' && digit(s[i + 1])) {
        i++;
        while (digit(s[i])) {
          i++;
        }
      }
      if (s[i] == 'e' || s[i] == 'E') {
        i++;
        if (s[i] == '+' || s[i] == '-') {
          i++;
        }
        while (digit(s[i])) {
          i++;
        }
      }
      if (s[i] == 'F' || s[i] == 'f') {
        i++;
      }
    }
    if (s[i] == 'L') {
      i++;
    }
  } else if (c == '"' || c == '\'') {
    while (s[i] && s[i] != c) {
      if (s[i] == '\\' && s[i + 1]) {
        i++;
      }
      i++;
    }
    if (!s[i]) {
      source_error(p->src, p->start, "unfinished string");
    }
    i++;
  } else if (c) {
    static Text const ops[] = {"..<", "===", "!==", "..", "?:", "?.", "!!", "++",
                               "--",  "==",  "!=",  "<=", ">=", "&&", "||", "+=",
                               "-=",  "*=",  "/=",  "%=", "->", NULL};
    for (int k = 0; ops[k]; k++) {
      if (!strncmp(s + p->start, ops[k], strlen(ops[k]))) {
        i = p->start + strlen(ops[k]);
        break;
      }
    }
  }
  p->pos = i;
  p->token = source_text(p->src->arena, s + p->start, i - p->start);
  return old;
}

static int at(Parser *p, Text s) {
  return !strcmp(p->token, s);
}

static int take(Parser *p, Text s) {
  if (!at(p, s)) {
    return 0;
  }
  next(p);
  return 1;
}

static void need(Parser *p, Text s) {
  if (!take(p, s)) {
    source_error(p->src, p->start, "expected '%s', found '%s'", s, p->token);
  }
}

static Text name(Parser *p) {
  if (!letter(*p->token)) {
    source_error(p->src, p->start, "expected identifier");
  }
  return next(p);
}

static void enter(Parser *p) {
  if (++p->depth > 200) {
    source_error(p->src, p->start, "Kotlin nesting limit");
  }
}

static Text type(Parser *p) {
  enter(p);
  if (take(p, "(")) {
    Text args = "";
    int index = 0;
    while (!take(p, ")")) {
      Text t = type(p);
      args = fmt(p, "%s%sarg%d:%s", args, index ? "," : "", index, t);
      index++;
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    need(p, "->");
    Text result = type(p);
    p->depth--;
    return fmt(p, "(%s)=>%s", args, result);
  }
  Text n = name(p), t = n;
  if (take(p, "<")) {
    Text item = type(p);
    while (take(p, ",")) {
      type(p);
    }
    need(p, ">");
    t = fmt(p, "%s[]", item);
  } else if (!strcmp(n, "Boolean")) {
    t = "boolean";
  } else if (!strcmp(n, "String") || !strcmp(n, "Char")) {
    t = "string";
  } else if (!strcmp(n, "Unit")) {
    t = "void";
  } else if (!strcmp(n, "Any")) {
    t = "any";
  } else if (!strcmp(n, "Int") || !strcmp(n, "Double") || !strcmp(n, "Float") ||
             !strcmp(n, "Short") || !strcmp(n, "Long") || !strcmp(n, "Byte")) {
    t = "number";
  } else if (strstr(n, "Array")) {
    t = "number[]";
  }
  if (take(p, "?")) {
    t = fmt(p, "%s|null", t);
  }
  p->depth--;
  return t;
}

static Text expr(Parser *, int);
static Text statement(Parser *);

static Text arguments(Parser *p) {
  need(p, "(");
  Text args = "";
  while (!take(p, ")")) {
    Text a = expr(p, 0);
    args = fmt(p, "%s%s%s", args, *args ? "," : "", a);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  return args;
}

static Text lambda(Parser *p) {
  need(p, "{");
  Text param = "it";
  Parser look = *p;
  next(&look);
  if (at(&look, "->")) {
    param = name(p);
    need(p, "->");
  }
  Text body = expr(p, 0);
  need(p, "}");
  return fmt(p, "(%s:any)=>(%s)", param, body);
}

static Text literal(Parser *p, Text t) {
  int raw = !strncmp(t, "\"\"\"", 3);
  if (raw) {
    t = source_text(p->src->arena, t + 2, strlen(t) - 4);
  }
  if (!raw && (*t != '"' || !strchr(t, '$'))) {
    return t;
  }
  Text out = "`";
  size_t start = 1, i = 1;
  for (; t[i + 1]; i++) {
    if (raw && t[i] == '\\') {
      out = fmt(p, "%s%.*s\\\\", out, (int)(i - start), t + start);
      start = i + 1;
      continue;
    }
    if (t[i] == '\\') {
      i++;
      continue;
    }
    if (t[i] == '`') {
      out = fmt(p, "%s%.*s\\`", out, (int)(i - start), t + start);
      start = i + 1;
      continue;
    }
    if (t[i] != '$') {
      continue;
    }
    out = fmt(p, "%s%.*s", out, (int)(i - start), t + start);
    Parser q = *p;
    Source sub = {p->src->path, t + i + 1, strlen(t + i + 1), p->src->arena};
    q.src = &sub;
    q.pos = 0;
    next(&q);
    Text value;
    if (at(&q, "{")) {
      next(&q);
      value = expr(&q, 0);
      if (!at(&q, "}")) {
        source_error(p->src, p->start, "unfinished template");
      }
    } else if (letter(*q.token)) {
      value = q.token;
    } else {
      source_error(p->src, p->start, "invalid template");
    }
    p->ranges = q.ranges;
    p->sum = q.sum;
    out = fmt(p, "%s${%s}", out, value);
    i += q.pos;
    start = i + 1;
  }
  return fmt(p, "%s%.*s`", out, (int)(i - start), t + start);
}

static Text test_type(Parser *p, Text x) {
  Text t = type(p);
  if (!strcmp(t, "number") || !strcmp(t, "boolean") || !strcmp(t, "string")) {
    return fmt(p, "(typeof %s === \"%s\")", x, t);
  }
  return fmt(p, "(%s instanceof %s)", x, t);
}

/* Bind the subject once, even when it is a call with side effects. */
static Text choice(Parser *p) {
  int subject = take(p, "(");
  Text arg = "null";
  if (subject) {
    arg = expr(p, 0);
    need(p, ")");
  }
  need(p, "{");
  Text result = "";
  while (!take(p, "else")) {
    Text cond = "";
    do {
      Text test;
      if (subject && take(p, "is")) {
        test = test_type(p, "$subject");
      } else if (subject && take(p, "in")) {
        test = fmt(p, "%s.includes($subject)", expr(p, 0));
      } else {
        Text value = expr(p, 0);
        test = subject ? fmt(p, "$subject===%s", value) : value;
      }
      cond = fmt(p, "%s%s%s", cond, *cond ? "||" : "", test);
    } while (take(p, ","));
    need(p, "->");
    Text v = expr(p, 0);
    result = fmt(p, "%s(%s)?%s:", result, cond, v);
    take(p, ";");
  }
  need(p, "->");
  Text other = expr(p, 0);
  take(p, ";");
  need(p, "}");
  return fmt(p, "(($subject:any)=>(%s%s))(%s)", result, other, arg);
}

static Text primary(Parser *p) {
  if (take(p, "when")) {
    return choice(p);
  }
  if (at(p, "{")) {
    return lambda(p);
  }
  if (p->receiver && take(p, "this")) {
    return "$receiver";
  }
  if (take(p, "(")) {
    Text x = expr(p, 0);
    need(p, ")");
    return fmt(p, "(%s)", x);
  }
  if (take(p, "if")) {
    need(p, "(");
    Text cond = expr(p, 0);
    need(p, ")");
    Text a = expr(p, 0);
    need(p, "else");
    return fmt(p, "(%s?%s:%s)", cond, a, expr(p, 0));
  }
  if (at(p, "!") || at(p, "-") || at(p, "+") || at(p, "++") || at(p, "--")) {
    Text op = next(p);
    return fmt(p, "(%s%s)", op, expr(p, 12));
  }
  if (digit(*p->token)) {
    Text n = next(p);
    size_t len = strlen(n);
    if (n[len - 1] == 'L' ||
        (strchr("Ff", n[len - 1]) && strncmp(n, "0x", 2) && strncmp(n, "0X", 2))) {
      len--;
    }
    return source_text(p->src->arena, n, len);
  }
  if (*p->token == '"' || *p->token == '\'') {
    return literal(p, next(p));
  }
  Text n = name(p);
  if (has(p->getters, n) && !has(p->locals, n)) {
    return fmt(p, "%s()", n);
  }
  if (has(p->fields, n) && !has(p->locals, n)) {
    return fmt(p, "this.%s", n);
  }
  if (!strcmp(n, "println")) {
    return "$println";
  }
  if (!strcmp(n, "listOf") || !strcmp(n, "mutableListOf") || !strcmp(n, "emptyList") ||
      !strcmp(n, "arrayListOf") || !strcmp(n, "arrayOf") || !strcmp(n, "intArrayOf") ||
      !strcmp(n, "doubleArrayOf") || !strcmp(n, "booleanArrayOf")) {
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    return fmt(p, "[%s]", arguments(p));
  }
  if (!strcmp(n, "maxOf")) {
    return "Math.max";
  }
  if (!strcmp(n, "minOf")) {
    return "Math.min";
  }
  static Text const maths[] = {"abs",  "sqrt",  "sin",  "cos",  "tan",   "floor",
                               "ceil", "exp",   "min",  "max",  "log10", "log2",
                               "sign", "round", "asin", "acos", "atan",  "atan2",
                               "PI",   "E",     NULL};
  for (int i = 0; maths[i]; i++) {
    if (!strcmp(n, maths[i])) {
      return fmt(p, "Math.%s", n);
    }
  }
  if (isupper((unsigned char)*n) && at(p, "(")) {
    return fmt(p, "new %s(%s)", n, arguments(p));
  }
  return n;
}

static Text member(Parser *p, Text x, Text dot) {
  Text n = name(p);
  if (!strcmp(n, "size")) {
    n = "length";
  }
  if (!strcmp(n, "uppercase")) {
    n = "toUpperCase";
  }
  if (!strcmp(n, "lowercase")) {
    n = "toLowerCase";
  }
  if (!strcmp(n, "contains")) {
    n = "includes";
  }
  if (!strcmp(n, "add")) {
    n = "push";
  }
  if (!strcmp(n, "any")) {
    n = "some";
  }
  if (!strcmp(n, "all")) {
    n = "every";
  }
  if (!strcmp(n, "joinToString")) {
    n = "join";
  }
  if (at(p, "{")) {
    return fmt(p, "%s%s%s(%s)", x, dot, n, lambda(p));
  }
  if (!at(p, "(")) {
    return fmt(p, "%s%s%s", x, dot, n);
  }
  Text a = arguments(p);
  if (has(p->extensions, n)) {
    return fmt(p, "%s(%s%s%s)", n, x, *a ? "," : "", a);
  }
  if (!strcmp(n, "join") && !*a) {
    a = "\", \"";
  }
  if (!strcmp(n, "isEmpty")) {
    return fmt(p, "(%s.length===0)", x);
  }
  if (!strcmp(n, "isNotEmpty")) {
    return fmt(p, "(%s.length!==0)", x);
  }
  if (!strcmp(n, "first")) {
    return fmt(p, "%s[0]", x);
  }
  if (!strcmp(n, "last")) {
    return fmt(p, "%s.at(-1)", x);
  }
  if (!strcmp(n, "count")) {
    return fmt(p, "%s.length", x);
  }
  if (!strcmp(n, "take")) {
    return fmt(p, "%s.slice(0,%s)", x, a);
  }
  if (!strcmp(n, "drop")) {
    return fmt(p, "%s.slice(%s)", x, a);
  }
  if (!strcmp(n, "get")) {
    return fmt(p, "%s[%s]", x, a);
  }
  if (!strcmp(n, "reversed")) {
    return fmt(p, "%s.slice().reverse()", x);
  }
  if (!strcmp(n, "toString")) {
    return fmt(p, "String(%s)", x);
  }
  if (!strcmp(n, "toInt")) {
    return fmt(p, "Math.trunc(Number(%s))", x);
  }
  if (!strcmp(n, "toDouble")) {
    return fmt(p, "Number(%s)", x);
  }
  if (!strcmp(n, "sum")) {
    p->sum = 1;
    return fmt(p, "$sum(%s)", x);
  }
  return fmt(p, "%s%s%s(%s)", x, dot, n, a);
}

static Text expr(Parser *p, int min) {
  enter(p);
  Text x = primary(p);
  if (at(p, "<")) {
    Parser look = *p;
    next(&look);
    if (letter(*look.token)) {
      next(&look);
      if (take(&look, ">") && at(&look, "(")) {
        next(p);
        Text t = type(p);
        need(p, ">");
        x = fmt(p, "%s<%s>", x, t);
      }
    }
  }
  for (;;) {
    /* A newline separates when entries before infix words. */
    if (p->newline && (letter(*p->token) || at(p, "++") || at(p, "--") || at(p, "+") ||
                       at(p, "-") || at(p, "("))) {
      break;
    }
    if (take(p, "as")) {
      x = fmt(p, "(%s as %s)", x, type(p));
      continue;
    }
    if (min <= 6 && take(p, "is")) {
      x = test_type(p, x);
      continue;
    }
    if (at(p, ".") || at(p, "?.")) {
      Text dot = next(p);
      x = member(p, x, dot);
      continue;
    }
    if (at(p, "(")) {
      x = fmt(p, "%s(%s)", x, arguments(p));
      continue;
    }
    if (take(p, "[")) {
      Text index = expr(p, 0);
      need(p, "]");
      x = fmt(p, "%s[%s]", x, index);
      continue;
    }
    if (at(p, "++") || at(p, "--")) {
      x = fmt(p, "%s%s", x, next(p));
      continue;
    }

    static const struct {
      Text op, lower;
      int prec;
    } binary[] = {
        {"=", "=", 1},    {"+=", "+=", 1},  {"-=", "-=", 1},   {"*=", "*=", 1},
        {"/=", "/=", 1},  {"%=", "%=", 1},  {"||", "||", 2},   {"&&", "&&", 3},
        {"==", "===", 4}, {"!=", "!==", 4}, {"===", "===", 4}, {"!==", "!==", 4},
        {"<", "<", 5},    {">", ">", 5},    {"<=", "<=", 5},   {">=", ">=", 5},
        {"in", "in", 6},  {"?:", "??", 7},  {"and", "&", 8},   {"or", "|", 8},
        {"xor", "^", 8},  {"shl", "<<", 8}, {"shr", ">>", 8},  {"ushr", ">>>", 8},
        {"..", "1", 9},   {"..<", "2", 9},  {"until", "2", 9}, {"downTo", "-1", 9},
        {"+", "+", 10},   {"-", "-", 10},   {"*", "*", 11},    {"/", "/", 11},
        {"%", "%", 11},   {NULL, NULL, 0}};

    int i = 0;
    while (binary[i].op && !at(p, binary[i].op)) {
      i++;
    }
    int prec = binary[i].prec;
    if (!prec || prec < min) {
      break;
    }
    next(p);
    Text y = expr(p, prec + 1), op = binary[i].lower;
    if (prec == 9) {
      p->ranges = 1;
      x = fmt(p, "$range(%s,%s,%s)", x, y, op);
    } else if (prec == 6) {
      x = fmt(p, "%s.includes(%s)", y, x);
    } else {
      x = fmt(p, "(%s %s %s)", x, op, y);
    }
  }
  p->depth--;
  return x;
}

static Text block(Parser *p) {
  need(p, "{");
  Name *saved = p->locals;
  Text body = "";
  while (!take(p, "}")) {
    Text s = statement(p);
    body = fmt(p, "%s%s\n", body, s);
  }
  p->locals = saved;
  return fmt(p, "{%s}", body);
}

static Text stmt(Parser *p) {
  if (letter(*p->token)) {
    Parser look = *p;
    next(&look);
    if (at(&look, "@") && !at(p, "break") && !at(p, "continue")) {
      Text label = next(p);
      next(p);
      return fmt(p, "%s: %s", label, statement(p));
    }
  }
  if (take(p, ";")) {
    return "";
  }
  if (at(p, "{")) {
    return block(p);
  }
  if (at(p, "val") || at(p, "var")) {
    int immutable = take(p, "val");
    if (!immutable) {
      next(p);
    }
    Text n = name(p);
    Text t = take(p, ":") ? fmt(p, ":%s", type(p)) : "";
    if (take(p, "get")) {
      need(p, "(");
      need(p, ")");
      need(p, "=");
      bind_name(p, &p->getters, n);
      return fmt(p, "function %s()%s{return %s;}", n, t, expr(p, 0));
    }
    need(p, "=");
    Text v = expr(p, 0);
    bind_name(p, &p->locals, n);
    return fmt(p, "%s %s%s=%s;", immutable ? "const" : "let", n, t, v);
  }
  if (take(p, "for")) {
    need(p, "(");
    Text n = name(p);
    need(p, "in");
    Text values = expr(p, 0);
    need(p, ")");
    return fmt(p, "for(const %s of %s)%s", n, values, statement(p));
  }
  if (at(p, "if") || at(p, "while")) {
    Text keyword = next(p);
    need(p, "(");
    Text test = expr(p, 0);
    need(p, ")");
    Text body = statement(p);
    take(p, ";");
    Text other = !strcmp(keyword, "if") && take(p, "else")
                     ? fmt(p, "else %s", statement(p))
                     : "";
    return fmt(p, "%s(%s)%s%s", keyword, test, body, other);
  }
  if (take(p, "do")) {
    Text b = statement(p);
    need(p, "while");
    need(p, "(");
    Text test = expr(p, 0);
    need(p, ")");
    return fmt(p, "do %s while(%s);", b, test);
  }
  if (at(p, "break") || at(p, "continue")) {
    Text jump = next(p);
    return take(p, "@") ? fmt(p, "%s %s;", jump, name(p)) : fmt(p, "%s;", jump);
  }
  if (take(p, "return")) {
    return at(p, "}") || at(p, ";") ? "return;" : fmt(p, "return %s;", expr(p, 0));
  }
  return fmt(p, "%s;", expr(p, 0));
}

static Text statement(Parser *p) {
  enter(p);
  Text s = stmt(p);
  p->depth--;
  return s;
}

static Text function(Parser *p, int method) {
  Name *saved = p->locals;
  Text generic = "";
  if (take(p, "<")) {
    generic = fmt(p, "<%s>", name(p));
    need(p, ">");
  }
  Text n = name(p), args = "";
  if (take(p, ".")) {
    args = fmt(p, "$receiver:any");
    n = name(p);
    bind_name(p, &p->extensions, n);
    p->receiver = 1;
  }
  need(p, "(");
  while (!take(p, ")")) {
    Text arg = name(p);
    bind_name(p, &p->locals, arg);
    need(p, ":");
    Text t = type(p);
    Text def = take(p, "=") ? fmt(p, "=%s", expr(p, 0)) : "";
    args = fmt(p, "%s%s%s:%s%s", args, *args ? "," : "", arg, t, def);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  Text ret = take(p, ":") ? fmt(p, ":%s", type(p)) : "";
  Text body = take(p, "=") ? fmt(p, "{return %s;}", expr(p, 0)) : block(p);
  p->locals = saved;
  int main = !method && !strcmp(n, "main");
  p->receiver = 0;
  return fmt(p, "%s%s(%s)%s%s",
             method ? ""
             : main ? "export function "
                    : "function ",
             fmt(p, "%s%s", n, generic), args, ret, body);
}

static Text klass(Parser *p) {
  Text n = name(p), fields = "", params = "", init = "", methods = "";
  if (take(p, "(")) {
    while (!take(p, ")")) {
      if (!take(p, "val")) {
        need(p, "var");
      }
      Text field = name(p);
      bind_name(p, &p->fields, field);
      need(p, ":");
      Text t = type(p);
      fields = fmt(p, "%s%s:%s;", fields, field, t);
      params = fmt(p, "%s%s%s:%s", params, *params ? "," : "", field, t);
      init = fmt(p, "%sthis.%s=%s;", init, field, field);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (take(p, "{")) {
    while (!take(p, "}")) {
      need(p, "fun");
      methods = fmt(p, "%s%s", methods, function(p, 1));
      take(p, ";");
    }
  }
  p->fields = NULL;
  return fmt(p, "class %s{%s constructor(%s){%s}%s}", n, fields, params, init, methods);
}

Node *kotlin_parse(Source *source) {
  Parser state = {.src = source}, *p = &state;
  next(p);
  Text body = "";
  while (*p->token) {
    if (take(p, ";") || take(p, "public") || take(p, "private") ||
        take(p, "internal")) {
      continue;
    }
    if (take(p, "package") || take(p, "import")) {
      name(p);
      while (take(p, ".")) {
        if (take(p, "*")) {
          break;
        }
        name(p);
      }
      continue;
    }
    Text decl;
    if (take(p, "typealias")) {
      Text alias = name(p);
      need(p, "=");
      decl = fmt(p, "type %s=%s;", alias, type(p));
    } else if (take(p, "enum")) {
      need(p, "class");
      Text n = name(p);
      need(p, "{");
      Text values = "";
      int ordinal = 0;
      while (!take(p, "}")) {
        Text item = name(p);
        values =
            fmt(p, "%s%s:{name:\"%s\",ordinal:%d},", values, item, item, ordinal++);
        if (!take(p, ",")) {
          need(p, "}");
          break;
        }
      }
      decl = fmt(p, "const %s={%s};", n, values);
    } else if (take(p, "object")) {
      Text n = name(p);
      need(p, "{");
      Text fields = "";
      while (!take(p, "}")) {
        need(p, "val");
        Text field = name(p);
        if (take(p, ":")) {
          type(p);
        }
        need(p, "=");
        fields = fmt(p, "%s%s:%s,", fields, field, expr(p, 0));
        take(p, ";");
      }
      decl = fmt(p, "const %s={%s};", n, fields);
    } else if (take(p, "fun")) {
      decl = function(p, 0);
    } else if (at(p, "val") || at(p, "var")) {
      decl = statement(p);
    } else {
      take(p, "data");
      need(p, "class");
      decl = klass(p);
    }
    body = fmt(p, "%s%s\n", body, decl);
  }
  Text text = fmt(
      p, "import { print as $println } from \"ziran\";\n%s%s%s",
      p->ranges
          ? "function $range(a:number,b:number,mode:number){const "
            "r:number[]=[];if(mode===2)b--;if(mode<0){for(let "
            "i=a;i>=b;i--)r.push(i);}else{for(let i=a;i<=b;i++)r.push(i);}return r;}\n"
          : "",
      p->sum ? "function $sum(a:number[]){let total=0;for(const v of a) "
               "total+=v;return total;}\n"
             : "",
      body);
  Source *normalized = source_alloc(source->arena, sizeof *normalized);
  *normalized = (Source){source->path, text, strlen(text), source->arena};
  return source_parse(normalized, 0);
}
