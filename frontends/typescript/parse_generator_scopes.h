/* A generator keeps its variables in one frame. Before its body is cut into states, the
 * names of its blocks are told apart, and a closure made in a loop gets the variables
 * of its own turn.
 *
 * A statement that neither waits nor leaves stays whole and needs none of this. */
static int gen_escapes(const Node *n, int breaks, int repeats) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  switch (n->kind) {
  case N_YIELD:
  case N_RETURN:
    return 1;
  case N_VARIABLES:
    if (n->flags & F_VAR) {
      return 1;
    }
    break;
  case N_BREAK:
    return n->text || !breaks;
  case N_CONTINUE:
    return n->text || !repeats;
  case N_FOR_OF:
    if (n->flags & F_ASYNC) {
      return 1;
    }
    breaks = repeats = 1;
    break;
  case N_FOR:
  case N_FOR_IN:
  case N_WHILE:
  case N_DO:
    breaks = repeats = 1;
    break;
  case N_SWITCH:
    breaks = 1;
    break;
  default:
    break;
  }
  if (gen_escapes(n->a, breaks, repeats) || gen_escapes(n->b, breaks, repeats) ||
      gen_escapes(n->c, breaks, repeats) || gen_escapes(n->d, breaks, repeats)) {
    return 1;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (gen_escapes(item, breaks, repeats)) {
      return 1;
    }
  }
  return 0;
}

static int gen_whole(const Node *n) {
  switch (n->kind) {
  case N_BLOCK:
  case N_IF:
  case N_FOR:
  case N_FOR_IN:
  case N_FOR_OF:
  case N_WHILE:
  case N_DO:
  case N_TRY:
    return !gen_suspends((Node *)n) && !gen_escapes(n, 0, 0);
  default:
    return 0;
  }
}

typedef struct GenScope GenScope;

typedef struct GenName {
  struct GenName *next, *all;
  const char *name, *made; /* As written, and as the frame has it. */
  GenScope *scope;
  Node *function; /* What a function declaration of a block declares. */
  int captured, boxed, turn;
} GenName;

struct GenScope {
  GenScope *outer;
  GenName *names;
  Node *owner;   /* The block, switch, loop or try statement. */
  Node *closure; /* The outermost function around it inside the generator. */
  int whole, loop;
};

typedef struct GenUse {
  struct GenUse *next;
  Node *n, *closure;
  GenName *name;
} GenUse;

typedef struct GenNames {
  Generator *g;
  GenName *all;
  GenUse *uses, *last;
  int count;
} GenNames;

static GenScope *gen_scope(GenNames *s, GenScope *outer, Node *owner) {
  GenScope *scope = source_alloc(s->g->at->source->arena, sizeof *scope);
  *scope = (GenScope){.outer = outer, .owner = owner};
  if (outer) {
    scope->closure = outer->closure;
    scope->whole = outer->whole;
    scope->loop = outer->loop;
  }
  return scope;
}

static GenName *gen_declare(GenNames *s, GenScope *scope, const char *text) {
  for (GenName *known = scope->names; known; known = known->next) {
    if (!strcmp(known->name, text)) {
      return known;
    }
  }
  GenName *name = source_alloc(s->g->at->source->arena, sizeof *name);
  *name = (GenName){.next = scope->names, .all = s->all, .name = text, .scope = scope};
  scope->names = s->all = name;
  return name;
}

static void gen_declare_pattern(GenNames *s, GenScope *scope, Node *pattern) {
  if (!pattern) {
    return;
  }
  if (pattern->kind == N_NAME) {
    gen_declare(s, scope, pattern->text);
    return;
  }
  for (Node *b = pattern->items; b; b = b->next) {
    if (b->kind != N_EMPTY) {
      gen_declare_pattern(s, scope, b->a);
    }
  }
}

static void gen_declare_list(GenNames *s, GenScope *scope, Node *item) {
  for (; item; item = item->next) {
    if (item->kind == N_VARIABLES && !(item->flags & F_VAR)) {
      for (Node *b = item->items; b; b = b->next) {
        gen_declare_pattern(s, scope, b->a);
      }
    } else if (item->kind == N_FUNCTION && item->text) {
      gen_declare(s, scope, item->text)->function = item;
    }
  }
}

/* The `var` declarations of a function belong to all of it. */
static void gen_declare_vars(GenNames *s, GenScope *scope, Node *n) {
  if (!n || n->kind == N_FUNCTION) {
    return;
  }
  if (n->kind == N_VARIABLES && n->flags & F_VAR) {
    for (Node *b = n->items; b; b = b->next) {
      gen_declare_pattern(s, scope, b->a);
    }
  }
  gen_declare_vars(s, scope, n->a);
  gen_declare_vars(s, scope, n->b);
  gen_declare_vars(s, scope, n->c);
  gen_declare_vars(s, scope, n->d);
  for (Node *item = n->items; item; item = item->next) {
    gen_declare_vars(s, scope, item);
  }
}

static void gen_use(GenNames *s, GenScope *scope, Node *n) {
  GenName *name = NULL;
  for (GenScope *at = scope; at && !name; at = at->outer) {
    for (name = at->names; name && strcmp(name->name, n->text); name = name->next) {
    }
  }
  GenUse *use = source_alloc(s->g->at->source->arena, sizeof *use);
  *use = (GenUse){.n = n, .name = name, .closure = scope->closure};
  if (s->last) {
    s->last->next = use;
  } else {
    s->uses = use;
  }
  s->last = use;
}

static void gen_walk(GenNames *, GenScope *, Node *);

static void gen_walk_list(GenNames *s, GenScope *scope, Node *item) {
  for (; item; item = item->next) {
    gen_walk(s, scope, item);
  }
}

/* Of a type only `typeof NAME` reads a variable. The types of a class refer back to it.
 */
static void gen_walk_type(GenNames *s, GenScope *scope, Node *n, int depth) {
  if (!n || depth > 16 || n->kind < N_TYPE_NAME) {
    return;
  }
  if (n->kind == N_TYPE_QUERY) {
    gen_walk(s, scope, n->a);
    return;
  }
  gen_walk_type(s, scope, n->a, depth + 1);
  gen_walk_type(s, scope, n->b, depth + 1);
  for (Node *item = n->items; item; item = item->next) {
    gen_walk_type(s, scope, item, depth + 1);
  }
}

static void gen_walk_function(GenNames *s, GenScope *scope, Node *n) {
  GenScope *own = gen_scope(s, scope, n);
  own->whole = 1;
  if (!own->closure) {
    own->closure = n;
  }
  GenName *declared = scope->names;
  while (declared && declared->function != n) {
    declared = declared->next;
  }
  if (n->text && !declared) {
    gen_declare(s, own, n->text);
    own = gen_scope(s, own, n);
  }
  for (Node *param = n->items; param; param = param->next) {
    gen_declare_pattern(s, own, param->a);
  }
  gen_declare_vars(s, own, n->a);
  for (Node *param = n->items; param; param = param->next) {
    gen_walk(s, own, param->a);
    gen_walk(s, own, param->b);
    gen_walk_type(s, own, param->annotation, 0);
  }
  gen_walk_type(s, own, n->annotation, 0);
  gen_walk(s, own, n->a);
}

static void gen_walk(GenNames *s, GenScope *scope, Node *n) {
  if (!n) {
    return;
  }
  if (n->kind == N_NAME) {
    if (n->text) {
      gen_use(s, scope, n);
    }
    return;
  }
  if (n->kind == N_FUNCTION) {
    gen_walk_function(s, scope, n);
    return;
  }
  if (n->kind >= N_TYPE_NAME) {
    gen_walk_type(s, scope, n, 0);
    return;
  }
  if (n->kind == N_SWITCH) {
    gen_walk(s, scope, n->a);
    GenScope *own = gen_scope(s, scope, n);
    own->whole |= !gen_suspends(n->a) && !gen_switch_leaves(n->b);
    gen_declare_list(s, own, n->b->items);
    gen_walk_list(s, own, n->b->items);
    return;
  }
  int loop = n->kind == N_FOR || n->kind == N_FOR_OF || n->kind == N_FOR_IN ||
             n->kind == N_WHILE || n->kind == N_DO;
  if (n->kind == N_BLOCK || loop || n->kind == N_TRY || n->kind == N_IF) {
    GenScope *own = gen_scope(s, scope, n);
    own->whole |= gen_whole(n);
    own->loop |= loop && !own->whole;
    if (n->kind == N_BLOCK) {
      gen_declare_list(s, own, n->items);
    } else if (n->kind == N_TRY) {
      GenScope *handler = gen_scope(s, own, n);
      gen_declare_pattern(s, handler, n->b);
      gen_walk(s, own, n->a);
      gen_walk(s, handler, n->b);
      gen_walk(s, handler, n->c);
      gen_walk(s, own, n->d);
      return;
    } else if (n->kind == N_FOR || n->kind == N_FOR_OF || n->kind == N_FOR_IN) {
      gen_declare_list(s, own, n->a);
    }
    scope = own;
  }
  gen_walk(s, scope, n->a);
  gen_walk(s, scope, n->b);
  gen_walk(s, scope, n->c);
  gen_walk(s, scope, n->d);
  gen_walk_type(s, scope, n->annotation, 0);
  gen_walk_list(s, scope, n->items);
}

/* The part after the unit separator tells variables apart and is no part of a
 * function's name. */
static const char *gen_distinct(GenNames *s, const char *name) {
  size_t size = strlen(name) + 16;
  char *text = source_alloc(s->g->at->source->arena, size);
  snprintf(text, size, "%s\x1f%d", name, ++s->count);
  return text;
}

static Node *gen_any(Generator *g, Node *value) {
  Node *cast = gen_node(g, N_CAST, "as");
  cast->a = value ? value : gen_node(g, N_UNDEFINED, NULL);
  cast->annotation = gen_node(g, N_TYPE_NAME, "any");
  return cast;
}

/* `{ v: VALUE }` holds a variable of one turn of a loop. */
static Node *gen_box(Generator *g, Node *value) {
  Node *box = gen_node(g, N_OBJECT, NULL);
  box->items = gen_node(g, N_PROPERTY, "v");
  box->items->a = gen_any(g, value);
  return box;
}

static Node *gen_bind_local(Generator *g, const char *name, Node *value) {
  Node *b = gen_node(g, N_BIND, NULL);
  b->a = gen_name(g, name);
  b->b = value;
  b->annotation = gen_node(g, N_TYPE_NAME, "any");
  return b;
}

/* Whether N, or a function in it, uses BOX, or any box when that is NULL. */
static int gen_uses_box(GenNames *s, const Node *n, const GenName *box) {
  if (!n) {
    return 0;
  }
  if (n->kind >= N_TYPE_NAME) {
    return 0;
  }
  if (n->kind == N_NAME) {
    for (const GenName *name = box ? box : s->all; name; name = name->all) {
      if (name->boxed && n->text == name->made) {
        return 1;
      }
      if (box) {
        break;
      }
    }
    return 0;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (gen_uses_box(s, item, box)) {
      return 1;
    }
  }
  return gen_uses_box(s, n->a, box) ||
         (n->kind != N_FUNCTION &&
          (gen_uses_box(s, n->b, box) || gen_uses_box(s, n->c, box) ||
           gen_uses_box(s, n->d, box)));
}

/* Makes `((BOXES) => { const NAME = N; return NAME; })(BOXES)` of the expression N, so
 * that its functions keep the boxes of this turn. */
static void gen_keep_turn(GenNames *s, Node *n, const char *name) {
  Generator *g = s->g;
  Node *copy = source_alloc(n->source->arena, sizeof *copy);
  *copy = *n;
  copy->next = NULL;
  Node *maker = gen_node(g, N_FUNCTION, NULL);
  maker->flags = F_ARROW;
  maker->start = n->start;
  Node *params = NULL, *args = NULL, *first = NULL;
  for (GenName *box = s->all; box; box = box->all) {
    if (box->boxed && gen_uses_box(s, copy, box)) {
      parse_append(&maker->items, &params, gen_param(g, box->made, "any"));
      parse_append(&first, &args, gen_name(g, box->made));
    }
  }
  const char *made = gen_distinct(s, name ? name : "[[made]]");
  Node *vars = gen_node(g, N_VARIABLES, NULL);
  vars->flags = F_CONST;
  vars->items = gen_node(g, N_BIND, NULL);
  vars->items->a = gen_name(g, made);
  vars->items->b = copy;
  vars->next = gen_node(g, N_RETURN, NULL);
  vars->next->a = gen_name(g, made);
  maker->a = gen_block(g, vars);
  Node *call = gen_node(g, N_CALL, NULL);
  call->start = n->start;
  call->end = n->end;
  call->next = n->next;
  call->a = maker;
  call->items = first;
  *n = *call;
}

static const char *gen_target_name(const Node *target) {
  if (target->kind == N_GET && target->a->kind == N_NAME &&
      strchr(target->a->text, '\x1f')) {
    target = target->a;
  }
  return target->kind == N_NAME ? target->text : NULL;
}

static void gen_keep_turns(GenNames *, Node *, const char *);

/* A pattern is no literal: only its keys and defaults are expressions. */
static void gen_keep_target(GenNames *s, Node *target) {
  if (!target) {
    return;
  }
  if (target->kind != N_OBJECT && target->kind != N_ARRAY) {
    gen_keep_turns(s, target, NULL);
    return;
  }
  for (Node *b = target->items; b; b = b->next) {
    if (b->a) {
      gen_keep_target(s, b->a);
      gen_keep_turns(s, b->b, gen_target_name(b->a));
    }
    gen_keep_turns(s, b->c, NULL);
  }
}

/* Every function that uses a box is made with the box of this turn. */
static void gen_keep_turns(GenNames *s, Node *n, const char *name) {
  if (!n) {
    return;
  }
  if (n->kind == N_FUNCTION) {
    for (const GenName *declared = s->all; declared; declared = declared->all) {
      if (declared->function == n) {
        return; /* gen_turn_functions looks after it. */
      }
    }
    if (gen_uses_box(s, n, NULL)) {
      gen_keep_turn(s, n, name);
    }
    return;
  }
  if ((n->kind == N_OBJECT || (n->kind == N_CALL && n->a->kind == N_FUNCTION)) &&
      !gen_suspends(n)) {
    if (gen_uses_box(s, n, NULL)) {
      gen_keep_turn(s, n, name);
    }
    return;
  }
  if (n->kind == N_BIND || (n->kind == N_BINARY && !strcmp(n->text, "="))) {
    name = gen_target_name(n->a);
    if (n->a->kind == N_GET && name && n->b && n->b->kind == N_FUNCTION &&
        !n->b->text) {
      gen_keep_turn(s, n->b, name); /* Only a variable gives its name. */
      return;
    }
    gen_keep_target(s, n->a);
    gen_keep_turns(s, n->b, name);
    return;
  }
  if (n->kind == N_FOR_OF || n->kind == N_FOR_IN) {
    gen_keep_target(s, n->a);
  } else {
    gen_keep_turns(s, n->a, NULL);
  }
  if (n->kind == N_TRY) {
    gen_keep_target(s, n->b);
  } else {
    gen_keep_turns(s, n->b, NULL);
  }
  gen_keep_turns(s, n->c, NULL);
  gen_keep_turns(s, n->d, NULL);
  for (Node *item = n->items; item; item = item->next) {
    gen_keep_turns(s, item, NULL);
  }
}

/* The function declarations of SCOPE that use a box become variables. */
static void gen_turn_functions(GenNames *s, GenScope *scope, Node **head, Node **tail) {
  Generator *g = s->g;
  for (GenName *name = scope->names; name; name = name->next) {
    if (!name->turn) {
      continue;
    }
    Node *value = source_alloc(g->at->source->arena, sizeof *value), *made;
    *value = *name->function;
    value->text = NULL; /* The variable gives its name. */
    value->next = NULL;
    Node *after = name->function->next;
    *name->function = *gen_node(g, N_EMPTY, NULL);
    name->function->next = after;
    gen_keep_turn(s, value, name->name);
    if (name->boxed) {
      Node *target = gen_node(g, N_GET, "v");
      target->a = gen_name(g, name->made);
      made = gen_node(g, N_BINARY, "=");
      made->a = target;
      made->b = value;
      made = gen_expr(g, made);
    } else {
      made = gen_node(g, N_VARIABLES, NULL);
      made->flags = F_CONST;
      made->items = gen_bind_local(g, name->name, value);
    }
    parse_append(head, tail, made);
  }
}

/* Makes the boxes of SCOPE at the start of each turn. */
static void gen_turn_scope(GenNames *s, GenScope *scope) {
  Generator *g = s->g;
  Node *owner = scope->owner, *head = NULL, *tail = NULL, *binds = NULL, *last = NULL;
  for (GenName *name = scope->names; name; name = name->next) {
    if (name->boxed) {
      parse_append(&binds, &last, gen_bind_local(g, name->made, gen_box(g, NULL)));
    }
  }
  if (binds) {
    Node *vars = gen_node(g, N_VARIABLES, NULL);
    vars->items = binds;
    parse_append(&head, &tail, vars);
  }
  gen_turn_functions(s, scope, &head, &tail);
  if (!head) {
    return;
  }
  if (owner->kind == N_BLOCK) {
    tail->next = owner->items;
    owner->items = head;
  } else if (owner->kind == N_SWITCH) {
    Node *copy = source_alloc(owner->source->arena, sizeof *copy);
    *copy = *owner;
    copy->next = NULL;
    tail->next = copy;
    owner->kind = N_BLOCK;
    owner->text = NULL;
    owner->a = owner->b = NULL;
    owner->items = head;
  } else if (owner->kind == N_TRY) {
    const char *caught = gen_distinct(s, "[[caught]]");
    Node *bind = gen_node(g, N_BIND, NULL);
    bind->a = owner->b;
    bind->b = gen_name(g, caught);
    owner->b = gen_name(g, caught);
    last->next = bind;
    head->next = owner->c->items;
    owner->c->items = head;
  } else {
    last->next = owner->a->items;
    owner->a->items = binds;
    if (owner->kind == N_FOR) {
      /* The next turn starts with the values of the last one. */
      for (GenName *name = scope->names; name; name = name->next) {
        if (name->boxed) {
          Node *copy =
              gen_assign(g, name->made, gen_box(g, gen_get(g, name->made, "v")))->a;
          if (owner->c) {
            Node *both = gen_node(g, N_BINARY, ",");
            both->a = copy;
            both->b = owner->c;
            copy = both;
          }
          owner->c = copy;
        }
      }
    }
  }
}

static int gen_name_clashes(GenNames *s, const GenName *name) {
  for (const GenName *other = s->all; other; other = other->all) {
    if (other != name && !strcmp(other->name, name->name)) {
      return 1;
    }
  }
  for (const GenUse *use = s->uses; use; use = use->next) {
    if (!use->name && !strcmp(use->n->text, name->name)) {
      return 1;
    }
  }
  return 0;
}

static void gen_name_scopes(Generator *g, Node *fn) {
  GenNames s = {.g = g};
  GenScope *top = gen_scope(&s, NULL, fn);
  for (Node *param = fn->items; param; param = param->next) {
    gen_declare_pattern(&s, top, param->a);
  }
  gen_declare_vars(&s, top, fn->a);
  gen_declare_list(&s, top, fn->a->items);
  gen_walk_list(&s, top, fn->a->items);
  for (GenUse *use = s.uses; use; use = use->next) {
    if (use->closure && use->name && !use->name->scope->closure) {
      use->name->captured = 1;
    }
  }
  int boxes = 0;
  for (GenName *name = s.all; name; name = name->all) {
    GenScope *scope = name->scope;
    name->boxed = name->captured && scope->loop && !scope->whole && !name->function;
    boxes += name->boxed;
  }
  for (int more = boxes; more;) {
    more = 0;
    for (GenName *name = s.all; name; name = name->all) {
      for (GenUse *use = s.uses; use && name->function && !name->turn;
           use = use->next) {
        if (use->closure == name->function && use->name && use->name->boxed) {
          name->turn = more = 1;
          name->boxed = !name->scope->whole;
        }
      }
    }
  }
  for (GenName *name = s.all; name; name = name->all) {
    if (name->scope != top && !name->scope->whole &&
        (name->boxed || gen_name_clashes(&s, name))) {
      name->made = gen_distinct(&s, name->name);
      if (name->function) {
        name->function->text = name->made;
      }
    }
  }
  for (GenUse *use = s.uses; use; use = use->next) {
    if (!use->name || !use->name->made || use->n->kind != N_NAME ||
        use->n->text == use->name->made) {
      continue;
    }
    if (use->name->boxed) {
      use->n->kind = N_GET;
      use->n->a = gen_name(g, use->name->made);
      use->n->text = "v";
    } else {
      use->n->text = use->name->made;
    }
  }
  if (boxes) {
    gen_keep_turns(&s, fn->a, NULL);
    for (GenName *name = s.all; name; name = name->all) {
      int first = name->boxed || name->turn;
      for (GenName *before = name->scope->names; before != name && first;
           before = before->next) {
        first = !before->boxed && !before->turn;
      }
      if (first) {
        gen_turn_scope(&s, name->scope);
      }
    }
  }
}
