/* Aggregate layouts belong to the source arena. Every field and element has
 * its own cell, so a var argument passes the same address as an assignment. */
#define PS_AGGREGATES 1

typedef struct Aggregate {
  Kind kind;
  Binding *fields;
  unsigned id;
  struct Aggregate *next;
} Aggregate;

static Kind ps_set = {
    .name = "set", .normalized = "boolean[]", .initial = "$emptySet()"};

static Aggregate *new_aggregate(Parser *p) {
  Aggregate *a = source_alloc(p->src->arena, sizeof *a);
  a->id = ++p->serial;
  a->next = p->aggregates;
  p->aggregates = a;
  a->kind.initial = fmt(p, "$new%u()", a->id);
  return a;
}

static Value indexed(Parser *p, Value v) {
  while (at(p, "[") || at(p, ".")) {
    if (take(p, ".")) {
      if (!eq(v.type->name, "record")) {
        fail(p, "expected record");
      }
      Text n = name(p);
      Binding *f = ((Aggregate *)v.type)->fields;
      while (f && !eq(f->name, n)) {
        f = f->next;
      }
      if (!f) {
        fail(p, fmt(p, "unknown record field %s", n));
      }
      Text box = fmt(p, "%s.%s", v.code, f->id);
      v = (Value){f->type, fmt(p, "%s.v", box), v.box ? box : NULL};
      continue;
    }
    need(p, "[");
    do {
      Value idx = expression(p, 1);
      check(p, &integer, idx.type);
      if (v.type == &string) {
        v = value(&string, fmt(p, "%s[(%s)-1]", v.code, idx.code));
        continue;
      }
      Kind *t = v.type;
      if (!t->element) {
        fail(p, "expected array");
      }
      Text box =
          t->count < 0
              ? fmt(p, "$at%u(%s,%s)", ((Aggregate *)t)->id, v.code, idx.code)
              : fmt(p, "%s[$index(%s,%d,%d)]", v.code, idx.code, t->low, t->count);
      v = (Value){t->element, fmt(p, "%s.v", box), v.box ? box : NULL};
    } while (take(p, ","));
    need(p, "]");
  }
  return v;
}

static int bound(Parser *p, int precedence) {
  enter(p);
  int sign = take(p, "-") ? -1 : 1;
  if (sign > 0) {
    take(p, "+");
  }
  PsToken *t = p->tok;
  double n;
  if (take(p, "(")) {
    n = bound(p, 1);
    need(p, ")");
  } else if (t->kind == TOK_NUMBER) {
    p->tok++;
    n = t->number;
  } else {
    Binding *b = t->kind == TOK_NAME ? find(p, t->text) : NULL;
    if (!b || !b->constant || b->type != &integer) {
      fail(p, "expected integer array bound");
    }
    char *end;
    n = strtod(b->constant, &end);
    p->tok++;
    if (*end) {
      fail(p, "expected integer array bound");
    }
  }
  if (!(n >= -1000000000 && n <= 1000000000) || n != (int)n) {
    fail(p, "invalid array bound");
  }
  long long lhs = sign * (int)n;
  for (;;) {
    int rank = at(p, "*") || at(p, "div") || at(p, "mod") ? 2
               : at(p, "+") || at(p, "-")                 ? 1
                                                          : 0;
    if (rank < precedence) {
      break;
    }
    Text op = p->tok++->text;
    int rhs = bound(p, rank + 1);
    if (eq(op, "+")) {
      lhs += rhs;
    } else if (eq(op, "-")) {
      lhs -= rhs;
    } else if (eq(op, "*")) {
      lhs *= rhs;
    } else if (!rhs) {
      fail(p, "division by zero in array bound");
    } else if (eq(op, "div")) {
      lhs /= rhs;
    } else {
      lhs %= rhs;
    }
    if (lhs < -1000000000 || lhs > 1000000000) {
      fail(p, "invalid array bound");
    }
  }
  p->depth--;
  return (int)lhs;
}

static Kind *array_type(Parser *p, int fixed) {
  enter(p);
  int lo = 0, count = -1;
  if (fixed) {
    lo = bound(p, 1);
    need(p, "..");
    int hi = bound(p, 1);
    if (hi < lo || hi - lo >= 1000000) {
      fail(p, "invalid array bounds");
    }
    count = hi - lo + 1;
  }
  Kind *e;
  if (fixed && take(p, ",")) {
    e = array_type(p, 1);
  } else {
    if (fixed) {
      need(p, "]");
    }
    need(p, "of");
    e = type(p);
  }
  p->depth--;
  for (Aggregate *a = p->aggregates; a; a = a->next) {
    if (a->kind.element == e && a->kind.low == lo && a->kind.count == count) {
      return &a->kind;
    }
  }
  Aggregate *a = new_aggregate(p);
  a->kind.name = "array";
  a->kind.normalized = fmt(p, "{v:%s}[]", e->normalized);
  a->kind.element = e;
  a->kind.low = lo;
  a->kind.count = count;
  return &a->kind;
}

static Kind *aggregate_type(Parser *p) {
  if (take(p, "(")) {
    int ordinal = 0;
    do {
      Binding *b = declare(p, name(p));
      b->type = &integer;
      b->readonly = 1;
      b->constant = fmt(p, "%d", ordinal++);
      emit(p, fmt(p, "const %s:{v:number}={v:%s};", b->id, b->constant));
    } while (take(p, ","));
    need(p, ")");
    return &integer;
  }
  if (take(p, "array")) {
    return array_type(p, take(p, "["));
  }
  if (take(p, "set")) {
    need(p, "of");
    enter(p);
    check(p, &integer, type(p));
    p->depth--;
    p->sets = 1;
    return &ps_set;
  }
  if (!take(p, "record")) {
    return NULL;
  }
  enter(p);
  Aggregate *a = new_aggregate(p);
  a->kind.name = "record";
  Binding **tail = &a->fields;
  Text layout = "{";
  while (!take(p, "end")) {
    Binding **group = tail;
    do {
      Text n = name(p);
      for (Binding *b = a->fields; b; b = b->next) {
        if (eq(n, b->name)) {
          fail(p, "duplicate record field");
        }
      }
      Binding *f = source_alloc(p->src->arena, sizeof *f);
      f->name = n;
      f->id = fmt(p, "f%u", ++p->serial);
      *tail = f;
      tail = &f->next;
    } while (take(p, ","));
    need(p, ":");
    Kind *t = type(p);
    for (Binding *f = *group; f; f = f->next) {
      f->type = t;
      layout = fmt(p, "%s%s%s:{v:%s}", layout, f == a->fields ? "" : ",", f->id,
                   t->normalized);
    }
    if (!at(p, "end")) {
      need(p, ";");
    }
  }
  a->kind.normalized = fmt(p, "%s}", layout);
  p->depth--;
  return &a->kind;
}

/* Dynamic arrays share storage until SetLength. Sets are immutable values:
 * Include and Exclude install a new set in the destination cell. */
static Text aggregate_copy(Parser *p, Value v) {
  if (v.type->count > 0 || eq(v.type->name, "record")) {
    return fmt(p, "$copy%u(%s)", ((Aggregate *)v.type)->id, v.code);
  }
  return v.code;
}

static Value aggregate_literal(Parser *p) {
  need(p, "[");
  p->sets = 1;
  if (take(p, "]")) {
    return value(&ps_set, ps_set.initial);
  }
  /* Evaluate and validate each element once, in source order. Nesting each
   * call around the previous one retained every prefix in the arena. */
  Source literal = {.arena = p->src->arena};
  Parser items = {.output = &literal};
  emit(&items, "$set([");
  do {
    Value lo = expression(p, 1);
    check(p, &integer, lo.type);
    if (take(p, "..")) {
      Value hi = expression(p, 1);
      check(p, &integer, hi.type);
      emit(&items, fmt(p, "$range(%s,%s)", lo.code, hi.code));
    } else {
      emit(&items, fmt(p, "$single(%s)", lo.code));
    }
    if (at(p, ",")) {
      emit(&items, ",");
    }
  } while (take(p, ","));
  need(p, "]");
  emit(&items, "])");
  return value(&ps_set, literal.text);
}

static Value aggregate_binary(Parser *p, Value a, Text op, Value b) {
  check(p, &ps_set, b.type);
  if (eq(op, "in")) {
    check(p, &integer, a.type);
    return value(&boolean, fmt(p, "$member(%s,%s)", a.code, b.code));
  }
  check(p, &ps_set, a.type);
  int mode = eq(op, "+") ? 1 : eq(op, "-") ? 2 : eq(op, "*") ? 3 : 0;
  if (mode) {
    return value(&ps_set, fmt(p, "$combine(%s,%s,%d)", a.code, b.code, mode));
  }
  if (eq(op, "===") || eq(op, "!==") || eq(op, "<=") || eq(op, ">=")) {
    return value(&boolean, fmt(p, "%s$compare(%s,%s,%d)", eq(op, "!==") ? "!" : "",
                               a.code, b.code,
                               eq(op, "<=")   ? 1
                               : eq(op, ">=") ? 2
                                              : 0));
  }
  fail(p, "invalid set operator");
}

static int aggregate_action(Parser *p) {
  if (!at(p, "setlength") && !at(p, "include") && !at(p, "exclude")) {
    return 0;
  }
  Text n = name(p);
  need(p, "(");
  Value v = writable(p);
  need(p, ",");
  Value x = expression(p, 1);
  check(p, &integer, x.type);
  need(p, ")");
  if (eq(n, "setlength")) {
    if (v.type->count >= 0) {
      fail(p, "SetLength requires a dynamic array");
    }
    emit(p, fmt(p, "$resize%u(%s,%s);", ((Aggregate *)v.type)->id, v.box, x.code));
  } else {
    check(p, &ps_set, v.type);
    emit(p, fmt(p, "$change(%s,%s,%s);", v.box, x.code,
                eq(n, "include") ? "true" : "false"));
  }
  return 1;
}

static void record_helpers(Parser *p, Aggregate *a) {
  Text layout = a->kind.normalized;
  for (int copy = 0; copy < 2; copy++) {
    emit(p, fmt(p, "function $%s%u(%s):%s{return {", copy ? "copy" : "new", a->id,
                copy ? fmt(p, "x:%s", layout) : "", layout));
    for (Binding *f = a->fields; f; f = f->next) {
      Text init = copy ? aggregate_copy(p, value(f->type, fmt(p, "x.%s.v", f->id)))
                       : f->type->initial;
      emit(p, fmt(p, "%s%s:{v:%s}", f == a->fields ? "" : ",", f->id, init));
    }
    emit(p, "};}\n");
  }
}

static void array_helpers(Parser *p, Aggregate *a) {
  Kind *t = &a->kind, *e = t->element;
  Text layout = t->normalized;
  Text item = aggregate_copy(p, value(e, "x[i].v"));
  emit(p, fmt(p, "function $new%u():%s{const r:%s=[];", a->id, layout, layout));
  if (t->count > 0) {
    emit(p, fmt(p, "for(let i=0;i<%d;i++){r.push({v:%s});}return r;}\n", t->count,
                e->initial));
    emit(p, fmt(p,
                "function $copy%u(x:%s):%s{const r:%s=[];for(let "
                "i=0;i<x.length;i++){r.push({v:%s});}return r;}\n",
                a->id, layout, layout, layout, item));
  } else {
    emit(p, "return r;}\n");
    emit(p,
         fmt(p,
             "function $at%u(x:%s,i:number):{v:%s}{return x[$index(i,0,x.length)];}\n",
             a->id, layout, e->normalized));
    emit(p, fmt(p,
                "function $resize%u(b:{v:%s},n:number):void{"
                "if(n<0||n>1000000)throw 'invalid array length';"
                "const x=b.v;const r:%s=[];for(let i=0;i<n;i++){"
                "if(i<x.length){r.push({v:%s});}else{r.push({v:%s});}}b.v=r;}\n",
                a->id, layout, layout, item, e->initial));
  }
}

static void aggregate_finish(Parser *p) {
  for (Aggregate *a = p->aggregates; a; a = a->next) {
    if (a->kind.element) {
      array_helpers(p, a);
    } else {
      record_helpers(p, a);
    }
  }
  if (!p->sets) {
    return;
  }
  emit(p, "function $emptySet():boolean[]{const r:boolean[]=[];for(let "
          "i=0;i<256;i++){r.push(false);}return r;}\n"
          "function $member(i:number,s:boolean[]):boolean{return i>=0&&i<256&&s[i];}\n"
          "function $range(l:number,h:number):{lo:number,hi:number}{"
          "if(l<0||h>255)throw 'set element out of range';return {lo:l,hi:h};}\n"
          "function $single(i:number):{lo:number,hi:number}{return $range(i,i);}\n"
          "function $set(items:{lo:number,hi:number}[]):boolean[]{const s=$emptySet();"
          "for(let j=0;j<items.length;j++){const r=items[j];"
          "for(let i=r.lo;i<=r.hi;i++){s[i]=true;}}return s;}\n"
          "function $combine(a:boolean[],b:boolean[],op:number):boolean[]{const "
          "r:boolean[]=[];"
          "for(let "
          "i=0;i<256;i++){r.push(op===1?(a[i]||b[i]):(op===2?(a[i]&&!b[i]):(a[i]&&b[i])"
          "));}return r;}\n"
          "function $compare(a:boolean[],b:boolean[],op:number):boolean{for(let "
          "i=0;i<256;i++){"
          "if(op!==2&&a[i]&&!b[i])return false;if(op!==1&&b[i]&&!a[i])return "
          "false;}return true;}\n"
          "function $change(b:{v:boolean[]},i:number,on:boolean):void{"
          "b.v=$combine(b.v,$set([$single(i)]),on?1:2);}\n");
}
