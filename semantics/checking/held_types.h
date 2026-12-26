#ifndef ZIRAN_HELD_TYPES_H
#define ZIRAN_HELD_TYPES_H
#include <stdint.h>

/* As in tsc, a test or an assignment narrows a variable or member until the next write
 * that the checker sees on that path. Another function can write in between:
 *   x = null; load(); if (x === null) ...
 * The program is accepted with the narrowed type, but the value need not have it. Once
 * every module is checked, this gives such reads their declared type again, and what is
 * computed from them the type that follows. A type that says no less than the one
 * before changes nothing, so most programs keep every type. */
enum { HELD_ROUNDS = 12, HELD_PRECISE = 6, COVER_DEPTH = 3 };

typedef struct HeldResult {
  Node *function;
  Type *type;
  struct HeldResult *next;
} HeldResult;

enum { HELD_NODE, HELD_RETURN, HELD_NAME, HELD_NARROWED, HELD_SLOTS = 1024 };

typedef struct HeldBlock {
  struct HeldBlock *next;
  size_t count;

  /* Each operation starts with its node. Only returns need the enclosing
   * function. Names carry their resolved binding, never a snapshot of its type. */
  unsigned char kind[HELD_SLOTS];

  union {
    Node *node;
    Symbol *symbol;
  } entries[HELD_SLOTS];
} HeldBlock;

typedef struct {
  Arena scratch;
  HeldBlock *first, *last;
  Frontend *frontend;
  Node *function;
  HeldResult *results[256];
  int members; /* A member of some type holds more than it declares. */
  int round, changed;
} HeldTypes;

static int nullish_type(Type *t) {
  return t->kind == TYPE_UNION ? nullish_type(t->element) && nullish_type(t->result)
                               : t->kind == ZX_VOID || t->kind == ZX_NULL;
}

static int holds_null(Type *t) {
  return t->kind == TYPE_UNION ? holds_null(t->element) || holds_null(t->result)
                               : t->kind == ZX_NULL;
}

static int covers(Type *part, Type *t, int depth) {
  if (part == t || t->kind == TYPE_ANY || t->kind == TYPE_UNKNOWN) {
    return 1;
  }
  if (part->kind == TYPE_UNION) {
    return covers(part->element, t, depth) && covers(part->result, t, depth);
  }
  if (part->kind == TYPE_ANY || part->kind == TYPE_UNKNOWN) {
    return 0;
  }
  if (nullish_type(part) && t->kind != TYPE_NEVER && !nullish_type(t)) {
    return 1;
  }
  if (!check_assignable(part, t, 0)) {
    return 0;
  }
  if (t->kind == TYPE_UNION) {
    return covers(part, t->element, depth) || covers(part, t->result, depth) ||
           part->kind != ZX_OBJECT;
  }
  /* In a check any fits everywhere, but its values do not. */
  if (depth == COVER_DEPTH || part->kind != t->kind) {
    return 1;
  }
  if (part->kind == ZX_ARRAY) {
    return covers(part->element, t->element, depth + 1);
  }
  if (part->kind == ZX_FUNCTION) {
    return covers(part->result, t->result, depth + 1);
  }
  for (Symbol *p = part->kind == ZX_OBJECT ? part->properties : NULL; p; p = p->next) {
    Symbol *own = t->properties;
    while (own && strcmp(own->name, p->name)) {
      own = own->next;
    }
    if (own && own->type && p->type && !covers(p->type, own->type, depth + 1)) {
      return 0;
    }
  }
  return 1;
}

/* Whether code for a value of type T is right for every value of PART. Any type but
 * never and those of nothing allows for a missing value. */
int check_covers(Type *part, Type *t) {
  return covers(part, t, 0);
}

static Type *held_type(HeldTypes *h, Node *n) {
  return n->type ? n->type : frontend_primitive(h->frontend, TYPE_ANY);
}

static Type *held_union(HeldTypes *h, Type *a, Type *b) {
  if (h->round > HELD_PRECISE || a->kind == TYPE_ANY || b->kind == TYPE_ANY) {
    return frontend_primitive(h->frontend, TYPE_ANY);
  }
  return a->kind == TYPE_NEVER ? b : check_union(h->frontend, a, b);
}

/* The value of N can be one of T. */
static void hold(HeldTypes *h, Node *n, Type *t) {
  if (n->type && check_covers(t, n->type)) {
    n->nullable |= holds_null(t);
    return;
  }
  n->type = n->type ? held_union(h, n->type, t) : t;
  n->loose = 1;
  h->changed = 1;
}

static void hold_symbol(HeldTypes *h, Symbol *s, Type *t) {
  s = frontend_resolve(s);
  if (!s || (s->held && check_covers(t, s->held))) {
    return;
  }
  Type *before = s->held ? s->held : frontend_symbol_type(h->frontend, s);
  s->held = before->kind == TYPE_UNKNOWN ? frontend_primitive(h->frontend, TYPE_ANY)
                                         : held_union(h, before, t);
  h->changed = 1;
}

static Type *held_member(HeldTypes *h, Type *owner, const char *name, int optional) {
  Frontend *f = h->frontend;
  owner = check_without(f, check_without(f, owner, ZX_NULL), ZX_VOID);
  Type *t = owner && name ? check_property(f, owner, name) : NULL;
  return !t         ? frontend_primitive(f, TYPE_ANY)
         : optional ? held_union(h, t, frontend_undefined(f))
                    : t;
}

/* The names of a pattern take parts of a value of type T. */
static void hold_pattern(HeldTypes *h, Node *n, Type *t) {
  n = frontend_reference(n);
  if (n->kind == N_NAME) {
    hold_symbol(h, n->symbol, t);
    return;
  }
  for (Node *part = n->items; part && (n->kind == N_ARRAY || n->kind == N_OBJECT);
       part = part->next) {
    if (part->kind == N_BIND) {
      hold_pattern(h, part->a,
                   n->kind == N_OBJECT && !part->c && !(part->flags & F_REST)
                       ? held_member(h, t, part->text, 1)
                       : frontend_primitive(h->frontend, TYPE_ANY));
    }
  }
}

/* The declaration of the member that N reads or writes, where one is known. */
static Symbol *held_field(Node *n) {
  if (n->kind != N_GET || n->symbol || !n->text || !n->a->type) {
    return n->kind == N_GET ? n->symbol : NULL;
  }
  Symbol *field = n->a->type->kind == ZX_OBJECT ? n->a->type->properties : NULL;
  while (field && strcmp(field->name, n->text)) {
    field = field->next;
  }
  return field;
}

/* TARGET gets a value of type T that can differ from what the checker saw. */
static void hold_target(HeldTypes *h, Node *target, Type *t) {
  target = frontend_reference(target);
  if (target->kind != N_GET) {
    hold_pattern(h, target, t);
    return;
  }
  Symbol *field = held_field(target);
  if (field && field->type && !check_covers(t, field->type)) {
    hold_symbol(h, field, t);
    h->members = 1;
  }
}

/* The function that a call runs, if its declaration tells. */
static Node *held_callee(Node *callee) {
  callee = frontend_reference(callee);
  Symbol *s = callee->kind == N_NAME || callee->kind == N_GET ? callee->symbol : NULL;
  Node *n = s ? frontend_resolve(s)->declaration : callee;
  n = n && n->kind == N_BIND && n->b ? frontend_reference(n->b) : n;
  return n && n->kind == N_FUNCTION && !(n->flags & (F_GENERATOR | F_CLASS)) ? n : NULL;
}

/* There is at most one widened result for each function declaration. */
static HeldResult **held_slot(HeldTypes *h, Node *function) {
  size_t bucket = ((uintptr_t)function >> 4) % (sizeof h->results / sizeof *h->results);
  return &h->results[bucket];
}

static void hold_result(HeldTypes *h, Node *function, Type *t) {
  Type *type = function && !(function->flags & F_GENERATOR) ? function->type : NULL;
  Type *declared = type && type->kind == ZX_FUNCTION ? type->result : NULL;
  if (!declared) {
    return;
  }
  if (function->flags & F_ASYNC) {
    declared = frontend_awaited(h->frontend, declared);
    t = frontend_awaited(h->frontend, t);
  }
  int kind = frontend_kind(declared);
  /* A declared number or boolean result is tested where it leaves the function. */
  if (check_covers(t, declared) ||
      (function->annotation && (kind == ZX_NUMBER || kind == ZX_BOOLEAN))) {
    return;
  }
  HeldResult **slot = held_slot(h, function);
  HeldResult *known = *slot;
  while (known && known->function != function) {
    known = known->next;
  }
  if (!known) {
    known = source_alloc(&h->scratch, sizeof *known);
    *known = (HeldResult){function, t, *slot};
    *slot = known;
    h->changed = 1;
  } else if (!check_covers(t, known->type)) {
    known->type = held_union(h, known->type, t);
    h->changed = 1;
  }
}

/* A callback that gets a value of another type than the checker gave its parameters. */
static void hold_parameters(HeldTypes *h, Node *function) {
  Type *any = NULL;
  Type *type = function->type;
  size_t i = 0, fixed = type && type->kind == ZX_FUNCTION ? type->arity : 0;
  int own = 0;
  for (Node *p = function->items; p; p = p->next, i++) {
    if (p->annotation || (type && type->receiver && !i)) {
      continue;
    }
    if (!any) {
      any = frontend_primitive(h->frontend, TYPE_ANY);
    }
    hold_pattern(h, p->a, any);
    size_t place = i - (type && type->receiver ? 1 : 0);
    if (place >= fixed || type->parameters[place]->kind == TYPE_ANY) {
      continue;
    }
    if (!own) {
      Type *copy = frontend_primitive(h->frontend, ZX_FUNCTION);
      *copy = *type;
      copy->parameters = source_alloc(&h->frontend->arena, fixed * sizeof(Type *));
      memcpy(copy->parameters, type->parameters, fixed * sizeof(Type *));
      function->type = type = copy;
      own = 1;
    }
    type->parameters[place] = any;
  }
}

/* Whether the value of N or of a part that is written in it can differ. The type of
 * ["a", n] is the same for an n of either type, but a map takes it apart. */
static int holds_loose(const Node *n) {
  if (n->loose) {
    return 1;
  }
  int spread = n->kind == N_EMPTY || n->kind == N_PROPERTY;
  if (spread || n->kind == N_CAST) {
    return n->a && holds_loose(n->a);
  }
  if (n->kind == N_ARRAY || n->kind == N_OBJECT) {
    for (const Node *item = n->items; item; item = item->next) {
      if (holds_loose(item)) {
        return 1;
      }
    }
  }
  return 0;
}

static void held_call(HeldTypes *h, Node *n) {
  Frontend *f = h->frontend;
  Node *callee = frontend_reference(n->a), *function = held_callee(callee);
  int member = callee->kind == N_GET || callee->kind == N_INDEX, loose = 0;
  /* Only an unknown target can widen callback parameters. A known target
   * uses argument looseness only for a generic result. */
  if (!callee->loose && (!function || function->type_parameters)) {
    for (Node *item = n->items; item && !loose; item = item->next) {
      loose = holds_loose(item);
    }
  }
  int open = loose || callee->loose || (member && callee->a->loose);
  for (Node *item = open && !function ? n->items : NULL; item; item = item->next) {
    Node *value = frontend_reference(item);
    if (value->kind == N_FUNCTION && !(value->flags & F_CLASS)) {
      hold_parameters(h, value);
    }
  }
  if (callee->loose) {
    Type *t = callee->type;
    hold(h, n, t->kind == ZX_FUNCTION ? t->result : frontend_primitive(f, TYPE_ANY));
  } else if (loose && (!function || function->type_parameters)) {
    hold(h, n, frontend_primitive(f, TYPE_ANY));
  }
  for (HeldResult *r = function ? *held_slot(h, function) : NULL; r; r = r->next) {
    if (r->function == function) {
      hold(h, n, function->flags & F_ASYNC ? frontend_promise(f, r->type) : r->type);
      break;
    }
  }
}

/* Whether an operand of type T can be text or become some, or be a big integer. */
static int may_hold(Type *t, int text) {
  if (t->kind == TYPE_UNION) {
    return may_hold(t->element, text) || may_hold(t->result, text);
  }
  int kind = t->kind == TYPE_LITERAL ? t->element->kind : t->kind;
  return kind != ZX_NUMBER && kind != ZX_BOOLEAN && kind != ZX_VOID &&
         kind != ZX_NULL && kind != TYPE_NEVER && (text || kind != ZX_STRING);
}

static Type *held_arithmetic(HeldTypes *h, Type *a, Type *b, int text) {
  return frontend_primitive(h->frontend, may_hold(a, text) || (b && may_hold(b, text))
                                             ? TYPE_ANY
                                             : ZX_NUMBER);
}

static void held_binary(HeldTypes *h, Node *n) {
  if (!n->a->loose && !n->b->loose) {
    return;
  }
  const char *op = n->text;
  int assigns = parse_assignment_operator(op);
  int logical = !strncmp(op, "&&", 2) || !strncmp(op, "||", 2) || !strncmp(op, "??", 2);
  Type *a = held_type(h, n->a), *b = held_type(h, n->b);
  if (!strcmp(op, "=") || !strcmp(op, ",")) {
    if (!n->b->loose) {
      return;
    }
    hold(h, n, b);
  } else if (logical) {
    hold(h, n, held_union(h, a, b));
  } else if (assigns || strchr("+-*/%&|^", op[0]) || !strcmp(op, "<<") ||
             !strncmp(op, ">>", 2)) {
    int adds = op[0] == '+';
    /* Text plus anything is text, whatever the other value is. */
    int text = adds && ((n->flags & F_TEMPLATE) ||
                        (!n->a->loose && frontend_kind(a) == ZX_STRING) ||
                        (!n->b->loose && frontend_kind(b) == ZX_STRING));
    if (!text) {
      hold(h, n, held_arithmetic(h, a, b, adds));
    }
  }
  if (assigns && n->loose) {
    hold_target(h, n->a, held_type(h, n));
  } else if (!strcmp(op, "=")) {
    hold_target(h, n->a, b);
  }
}

static void held_array(HeldTypes *h, Node *n) {
  /* Avoid constructing a union that no item can propagate. */
  Node *first = n->items;
  for (; first; first = first->next) {
    Node *value = first->kind == N_EMPTY ? first->a : first;
    if (value && value->loose) {
      break;
    }
  }
  if (!first) {
    return;
  }
  Type *element = NULL;
  for (Node *item = n->items; item; item = item->next) {
    Type *t = item->kind != N_EMPTY ? held_type(h, item)
                                    : frontend_primitive(h->frontend, TYPE_ANY);
    element = element ? held_union(h, element, t) : t;
  }
  Type *t = frontend_primitive(h->frontend, ZX_ARRAY);
  t->element = element;
  hold(h, n, t);
}

static void held_object(HeldTypes *h, Node *n) {
  Type *shape = NULL;
  for (Node *p = n->items; p; p = p->next) {
    if (!p->a || !p->a->loose) {
      continue;
    }
    if ((p->flags & F_SPREAD) || p->b || !n->type || n->type->kind != ZX_OBJECT) {
      hold(h, n, frontend_primitive(h->frontend, TYPE_ANY));
      return;
    }
    if (!shape) {
      shape = frontend_primitive(h->frontend, ZX_OBJECT);
      *shape = *n->type;
      Symbol **end = &shape->properties;
      for (Symbol *s = n->type->properties; s; s = s->next, end = &(*end)->next) {
        *end = source_alloc(&h->frontend->arena, sizeof *s);
        **end = *s;
      }
    }
    for (Symbol *s = shape->properties; s; s = s->next) {
      if (p->text && !strcmp(s->name, p->text)) {
        s->type = held_union(h, s->type, p->a->type);
      }
    }
  }
  if (shape) {
    hold(h, n, shape);
  }
}

static void held_types(HeldTypes *h, Node *n);

/* A read whose narrowing another function can undo has its declared type. */
static void held_name(HeldTypes *h, Node *n, Symbol *name, int narrowed) {
  if (name->held) {
    hold(h, n, name->held);
  } else if (narrowed) {
    hold(h, n, frontend_symbol_type(h->frontend, name));
  }
}

static void held_read(HeldTypes *h, Node *n) {
  Frontend *f = h->frontend;
  Symbol *field = h->members ? held_field(n) : NULL;
  if (field && field->held) {
    hold(h, n, field->held);
  }
  if (!n->narrowed && !n->a->loose) {
    return;
  }
  Type *owner = held_type(h, n->a), *t = NULL;
  if (n->kind == N_GET) {
    t = held_member(h, owner, n->text, check_optional_descent(n));
  } else {
    owner = check_without(f, check_without(f, owner, ZX_NULL), ZX_VOID);
    t = owner && n->b->type ? check_index(f, owner, n->b->type) : NULL;
  }
  hold(h, n, t ? t : frontend_primitive(f, TYPE_ANY));
}

static void held_node(HeldTypes *h, Node *n) {
  Frontend *f = h->frontend;
  Symbol *name = NULL;
  int kind = HELD_NODE;
  switch (n->kind) {
  case N_NAME:
    name = frontend_resolve(n->symbol);
    if (!name) {
      return;
    }
    kind = n->narrowed ? HELD_NARROWED : HELD_NAME;
    held_name(h, n, name, n->narrowed);
    break;
  case N_GET:
  case N_INDEX:
    held_read(h, n);
    break;
  case N_CALL:
    held_call(h, n);
    break;
  case N_CONDITIONAL:
    if (n->b->loose || n->c->loose) {
      hold(h, n, held_union(h, held_type(h, n->b), held_type(h, n->c)));
    }
    break;
  case N_CAST:
  case N_NON_NULL:
  case N_JSX_EXPR:
    if (n->a && n->a->loose) {
      hold(h, n, n->a->type);
    }
    break;
  case N_AWAIT:
    if (n->a->loose) {
      hold(h, n, frontend_awaited(f, n->a->type));
    }
    break;
  case N_UNARY:
  case N_POSTFIX:
    if (n->a && n->a->loose &&
        (!strcmp(n->text, "-") || !strcmp(n->text, "~") || !strcmp(n->text, "++") ||
         !strcmp(n->text, "--"))) {
      hold(h, n, held_arithmetic(h, n->a->type, NULL, 0));
      if (n->loose && n->text[1]) {
        hold_target(h, n->a, n->type);
      }
    }
    break;
  case N_BINARY:
    held_binary(h, n);
    break;
  case N_ARRAY:
    held_array(h, n);
    break;
  case N_OBJECT:
    held_object(h, n);
    break;
  case N_FUNCTION:
    if (!n->a || n->a->kind == N_BLOCK) {
      return;
    }
    if (n->a->loose) {
      hold_result(h, n, n->a->type);
    }
    break;
  case N_RETURN:
    kind = HELD_RETURN;
    if (n->a && n->a->loose) {
      hold_result(h, h->function, n->a->type);
    }
    break;
  case N_BIND:
  case N_PARAM:
    if (!n->a || !n->b) {
      return;
    }
    if (n->b->loose) {
      hold_pattern(h, n->a, n->b->type);
    }
    break;
  case N_FOR_OF:
    if (n->b && n->b->loose && n->a) {
      Type *any = frontend_primitive(f, TYPE_ANY);
      if (n->a->kind != N_VARIABLES) {
        hold_target(h, n->a, any);
      }
      for (Node *bind = n->a->kind == N_VARIABLES ? n->a->items : NULL; bind;
           bind = bind->next) {
        hold_target(h, bind->a, any);
      }
    }
    break;
  default:
    return;
  }
  /* The tree, bindings and narrowing sites are fixed after checking. Record only
   * operations, preserving postorder and repeated visits to shared nodes.
   * Each later round reads the live types and loose flags in the same order. */
  if (h->round == 1) {
    HeldBlock *block = h->last;
    size_t slots = kind == HELD_NODE ? 1 : 2;
    if (!block || block->count + slots > HELD_SLOTS) {
      block = source_alloc(&h->scratch, sizeof *block);
      if (h->last) {
        h->last->next = block;
      } else {
        h->first = block;
      }
      h->last = block;
    }
    block->kind[block->count] = kind;
    block->entries[block->count++].node = n;
    if (name) {
      block->entries[block->count++].symbol = name;
    } else if (kind == HELD_RETURN) {
      block->entries[block->count++].node = h->function;
    }
  }
}

static void held_types(HeldTypes *h, Node *n) {
  if (n->kind >= N_TYPE_NAME || n->kind == N_TYPE || n->kind == N_INTERFACE) {
    return;
  }
  Node *outer = h->function;
  if (n->kind == N_FUNCTION) {
    h->function = n;
  }
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    held_types(h, child);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      held_types(h, rest[i]);
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    held_types(h, item);
  }
  h->function = outer;
  held_node(h, n);
}

void frontend_held_types(Frontend *f) {
  HeldTypes h = {.frontend = f, .changed = check_settle_doubts(f)};
  while (h.changed && h.round < HELD_ROUNDS) {
    h.round++;
    h.changed = 0;
    if (h.round > 1) {
      for (HeldBlock *block = h.first; block; block = block->next) {
        for (size_t i = 0; i < block->count; i++) {
          Node *n = block->entries[i].node;
          int kind = block->kind[i];
          if (kind == HELD_NAME || kind == HELD_NARROWED) {
            Symbol *name = block->entries[++i].symbol;
            held_name(&h, n, name, kind == HELD_NARROWED);
            continue;
          }
          if (kind == HELD_RETURN) {
            h.function = block->entries[++i].node;
          }
          held_node(&h, n);
        }
      }
      continue;
    }
    for (SourceModule *m = f->modules; m; m = m->next) {
      if (m->tree && m->index >= 0 && !frontend_javascript(m)) {
        held_types(&h, m->tree);
      }
    }
  }
  source_free(&h.scratch);
}

#endif
