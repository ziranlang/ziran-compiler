#ifndef ZIRAN_LOOP_TYPES_H
#define ZIRAN_LOOP_TYPES_H

/* A variable declared without a type, as in `let v;`, takes that of each value written
 * to it. What a turn of a loop finds in one depends on the turns before. So a loop that
 * writes one is checked with what is known before it, and again with what its turns
 * leave behind, until that adds nothing. Most loops settle at once. */
enum { LOOP_ROUNDS = 5 };

struct LoopVariable {
  Node *name;
  Type *turns;      /* What earlier turns can leave in it, as far as known. */
  Type *head;       /* What a turn starts with in this round. */
  Type *back, *out; /* What this round found at the ends of a turn and of the loop. */
  LoopVariable *next;
};

/* What a round changes apart from its own Check, to take it back. */
typedef struct {
  Node *node;
  Type *type;
  unsigned flags;
} LoopNode;

typedef struct {
  Symbol *symbol;
  Type *type;
} LoopSymbol;

typedef struct LoopTarget {
  BreakTarget *target, was;
  struct LoopTarget *next;
} LoopTarget;

typedef struct LoopLabel {
  CheckLabel *label;
  int exits;
  LoopVariable *variable, was;
  struct LoopLabel *next;
} LoopLabel;

typedef struct {
  LoopNode *nodes;
  LoopSymbol *symbols;
  size_t node_count, symbol_count, last, diagnostics;
  LoopTarget *targets;
  LoopLabel *labels;
  GeneratorTypes generator;
} LoopState;

/* A narrowed union or boolean can also change type between turns. Only revisit locals
 * with a narrower entry fact, as an unnarrowed union already covers every write. */
static LoopVariable *loop_variables(Check *c, Node *n) {
  LoopVariable *variables = NULL;
  for (LoopWrite *w = c->loop_writes; w; w = w->next) {
    if (w->loop != n) {
      continue;
    }
    Node *decl = w->symbol->declaration;
    Type *declared = w->symbol->type;
    Type *entry = declared &&
                          (declared->kind == ZX_BOOLEAN ||
                           (decl->annotation && declared->kind == TYPE_UNION)) &&
                          decl->a && decl->a->kind == N_NAME &&
                          !(decl->flags & (F_AMBIENT | F_CONST)) &&
                          (!(decl->flags & F_VAR) || declared->kind == ZX_BOOLEAN)
                      ? check_known(c, decl->a)
                      : NULL;
    if ((entry && entry != declared) || inferred_local(decl)) {
      LoopVariable *v = source_alloc(&c->frontend->arena, sizeof *v);
      *v = (LoopVariable){.name = decl->a, .next = variables};
      variables = v;
    }
  }
  return variables;
}

static int loop_covers(Type *wide, Type *t) {
  return wide->kind == TYPE_ANY ||
         (t->kind != TYPE_ANY && check_assignable(t, wide, 0));
}

static Type *loop_join(Check *c, Type *known, Type *t) {
  return !known || loop_covers(t, known) ? t
         : loop_covers(known, t)         ? known
                                         : check_flow_union(c->frontend, known, t);
}

/* A turn starts here: add what earlier ones can leave behind. */
static void loop_heads(Check *c, LoopVariable *v) {
  for (; v; v = v->next) {
    Type *known = check_known(c, v->name);
    known = known ? known : frontend_primitive(c->frontend, TYPE_ANY);
    v->head = v->turns ? loop_join(c, known, v->turns) : known;
    if (v->head != known) {
      check_remember(c, v->name, v->head);
      c->flow->written = 1;
      c->flow->since = 0;
    }
  }
}

/* A turn ends here, or with OUT the loop. */
static void loop_edge(Check *c, LoopVariable *v, int out) {
  for (; v; v = v->next) {
    Type *known = check_known(c, v->name), **found = out ? &v->out : &v->back;
    *found =
        loop_join(c, *found, known ? known : frontend_primitive(c->frontend, TYPE_ANY));
  }
}

static void loop_nodes(LoopState *s, Node *n) {
  if (!n || n->kind >= N_TYPE_NAME || n->kind == N_TYPE || n->kind == N_INTERFACE) {
    return;
  }
  if (s->nodes) {
    s->nodes[s->node_count] = (LoopNode){n, n->type, n->flags};
  }
  s->node_count++;
  s->last = n->start > s->last ? n->start : s->last;
  Node *children[] = {n->a, n->b, n->c, n->d};
  for (size_t i = 0; i < 4; i++) {
    loop_nodes(s, children[i]);
  }
  for (Node *item = n->items; item; item = item->next) {
    loop_nodes(s, item);
  }
}

static void loop_target(Check *c, LoopState *s, BreakTarget *target) {
  if (target) {
    LoopTarget *t = source_alloc(&c->frontend->arena, sizeof *t);
    *t = (LoopTarget){target, *target, s->targets};
    s->targets = t;
  }
}

static LoopState loop_state(Check *c, Node *n) {
  Arena *arena = &c->frontend->arena;
  LoopState s = {.diagnostics = arena->diagnostic_count,
                 .generator = c->generator ? *c->generator : (GeneratorTypes){0}};
  loop_nodes(&s, n);
  s.nodes = source_alloc(arena, s.node_count * sizeof *s.nodes);
  s.symbols = source_alloc(arena, s.node_count * sizeof *s.symbols);
  s.node_count = 0;
  loop_nodes(&s, n);
  for (size_t i = 0; i < s.node_count; i++) {
    Symbol *symbol = s.nodes[i].node->symbol;
    Node *decl = symbol ? symbol->declaration : NULL;
    if (decl && decl->source == n->source && decl->start >= n->start &&
        decl->start <= s.last) {
      s.symbols[s.symbol_count++] = (LoopSymbol){symbol, symbol->type};
    }
  }
  loop_target(c, &s, c->returns);
  for (CheckLabel *l = c->labels; l; l = l->next) {
    loop_target(c, &s, l->breaks);
    loop_target(c, &s, l->repeats);
    LoopVariable *v = l->variables;
    do {
      LoopLabel *label = source_alloc(arena, sizeof *label);
      *label = (LoopLabel){l, l->exits, v, v ? *v : (LoopVariable){0}, s.labels};
      s.labels = label;
      v = v ? v->next : NULL;
    } while (v);
  }
  return s;
}

static void loop_restore(Check *c, LoopState *s) {
  for (size_t i = 0; i < s->node_count; i++) {
    s->nodes[i].node->type = s->nodes[i].type;
    s->nodes[i].node->flags = s->nodes[i].flags;
  }
  for (size_t i = 0; i < s->symbol_count; i++) {
    s->symbols[i].symbol->type = s->symbols[i].type;
  }
  for (LoopTarget *t = s->targets; t; t = t->next) {
    *t->target = t->was;
  }
  for (LoopLabel *l = s->labels; l; l = l->next) {
    l->label->exits = l->exits;
    if (l->variable) {
      *l->variable = l->was;
    }
  }
  if (c->generator) {
    *c->generator = s->generator;
  }
  source_discard_diagnostics(&c->frontend->arena, s->diagnostics);
}

/* Whether the last round added nothing. If it did, the next one starts with it, or with
 * any for every variable when it is the LAST. */
static int loop_settled(Check *c, LoopVariable *first, int last) {
  int settled = 1;
  for (LoopVariable *v = first; v; v = v->next) {
    if (v->back && !loop_covers(v->head, v->back)) {
      v->turns = loop_join(c, v->turns, v->back);
      settled = 0;
    }
  }
  for (LoopVariable *v = first; v && !settled && last; v = v->next) {
    v->turns = !inferred_local(v->name->symbol->declaration)
                   ? v->name->symbol->type
                   : frontend_primitive(c->frontend, TYPE_ANY);
  }
  return settled;
}

static int check_loop(Check *, Node *, CheckLabel *, LoopVariable *);

static int check_settled_loop(Check *c, Node *n, CheckLabel *label) {
  LoopVariable *variables = loop_variables(c, n);
  if (!variables) {
    return check_loop(c, n, label, NULL);
  }
  LoopState before = loop_state(c, n);
  if (label) {
    label->variables = variables;
  }
  for (int round = 1;; round++) {
    Check next = *c;
    int terminal = check_loop(&next, n, label, variables);
    if (loop_settled(c, variables, round >= LOOP_ROUNDS - 1) || round > LOOP_ROUNDS) {
      *c = next;
      for (LoopVariable *v = variables; v; v = v->next) {
        if (v->out && check_known(c, v->name) != v->out) {
          check_remember(c, v->name, v->out);
          c->flow->written = 1;
          c->flow->since = 0;
        }
      }
      return terminal;
    }
    loop_restore(c, &before);
    for (LoopVariable *v = variables; v; v = v->next) {
      v->back = v->out = NULL;
    }
  }
}
#endif
