#ifndef ZIRAN_FLOW_EFFECTS_H
#define ZIRAN_FLOW_EFFECTS_H

/* What code can write, told by the name of the variable or member. The checker notes
 * which code ran after a test and before a read. Once every module is checked and all
 * types are known, this tells whether that code can write what was tested. */
enum { EFFECT_NAMES = 62, EFFECT_STEPS = 4096, EFFECT_DEPTH = 64 };

#define EFFECT_ELEMENTS (UINT64_C(1) << 63) /* Items under a number. */
#define EFFECT_KEYED (UINT64_C(1) << 62)    /* A member under a computed key. */
#define EFFECT_ANY UINT64_MAX

struct FlowChange {
  uint32_t at;
  int known, writes; /* CAUSE is what gets written. */
  Node *cause;       /* NULL for unknown code. */
  /* In a join, what ran in either branch after PREVIOUS. */
  FlowChange *previous, *left, *right;
  uint64_t effects;
};

struct FlowDoubt {
  Node *read;
  FlowChange *change;
  uint32_t since;
  int certain;
  Symbol *name; /* The variable that a pattern gives a member of TYPE. */
  Type *type;
  FlowDoubt *next;
};

/* A getter or setter that the program defines. The parser writes those of classes and
 * literals as calls of Object.defineProperty too. */
struct Accessor {
  const char *name;
  Node *function;
  int writes, own; /* A setter; a member that a spread copies. */
  Accessor *next;
};

typedef struct {
  Frontend *frontend;
  Scope *function; /* The called function, whose own variables nobody else sees. */
  /* Whether what leaves the code does not matter, as in an earlier turn of a loop. */
  int stays, depth;
} EffectScan;

static uint64_t code_effects(EffectScan *, Node *);

static uint64_t hashed_effect(uint32_t hash, const char *name) {
  for (const char *p = name; *p; p++) {
    hash = (hash ^ (unsigned char)*p) * 16777619u;
  }
  return UINT64_C(1) << (hash % EFFECT_NAMES);
}

static uint64_t variable_effect(const char *name) {
  return hashed_effect(84696351u, name);
}

static uint64_t name_effect(const char *name) {
  /* A shorter length drops items, and an item can be named by its text. */
  int items = !strcmp(name, "length") || (*name >= '0' && *name <= '9');
  return hashed_effect(2166136261u, name) | (items ? EFFECT_ELEMENTS : 0);
}

static uint64_t key_effect(const Node *key) {
  if (key->kind == N_STRING && key->text) {
    return name_effect(key->text);
  }
  int number = key->type && frontend_kind(key->type) == ZX_NUMBER;
  return number ? EFFECT_ELEMENTS : EFFECT_KEYED | EFFECT_ELEMENTS;
}

/* The writes that can change what the narrowed read N gives. */
static uint64_t read_effects(Node *n) {
  uint64_t effects = 0;
  for (; n->kind == N_GET || n->kind == N_INDEX || n->kind == N_NON_NULL;
       n = flow_receiver(n)) {
    if (n->kind == N_GET) {
      effects |= name_effect(n->text) | EFFECT_KEYED;
    } else if (n->kind == N_INDEX) {
      effects |= n->b->kind == N_STRING || frontend_kind(n->b->type) == ZX_NUMBER
                     ? key_effect(n->b) | EFFECT_KEYED
                     : EFFECT_ANY;
      effects |= n->b->kind == N_NAME ? variable_effect(n->b->text) : 0;
    }
  }
  return n->kind == N_NAME ? effects | variable_effect(n->text) : effects;
}

static void record_accessor(Frontend *f, const char *name, Node *function, int writes,
                            int own) {
  Accessor *a = source_alloc(&f->arena, sizeof *a);
  *a = (Accessor){name, function, writes, own, f->accessors};
  f->accessors = a;
  /* A computed key or Proxy trap can match any member name. */
  f->accessor_names |= name ? hashed_effect(1, name) : UINT64_MAX;
}

static void record_descriptor(Frontend *f, const char *name, Node *descriptor,
                              int own) {
  if (!descriptor || descriptor->kind != N_OBJECT) {
    /* A descriptor passed by reference may install either callback. */
    record_accessor(f, name, NULL, 0, 1);
    record_accessor(f, name, NULL, 1, 1);
    return;
  }
  for (Node *part = descriptor->items; part; part = part->next) {
    own |= part->text && !strcmp(part->text, "enumerable");
  }
  for (Node *part = descriptor->items; part; part = part->next) {
    int writes = part->text && !strcmp(part->text, "set");
    if (part->text && (writes || !strcmp(part->text, "get"))) {
      record_accessor(f, name, part->a, writes, own);
    }
  }
}

/* Follow constant aliases of a key or descriptor map. A declaration can
 * refer back to itself, including through a cycle of imports. */
static Node *descriptor_source(Node *n) {
  n = frontend_reference(n);
  for (int i = 0; i < EFFECT_DEPTH && n && n->kind == N_NAME && n->symbol; i++) {
    Symbol *s = frontend_resolve(n->symbol);
    Node *decl = s ? s->declaration : NULL;
    if (!decl || decl->kind != N_BIND || !(decl->flags & F_CONST) || !decl->b) {
      break;
    }
    n = frontend_reference(decl->b);
  }
  return n;
}

static void define_accessor(Frontend *f, Node *call) {
  Node *method = call->a;
  Node *arg = call->items ? call->items->next : NULL;
  if (!arg) {
    return;
  }
  if ((method->kind == N_NAME && frontend_builtin(method) == FRONTEND_PROXY) ||
      (method->kind == N_GET && !strcmp(method->text, "revocable") &&
       frontend_builtin(method->a) == FRONTEND_PROXY)) {
    /* A spread can invoke a get trap even when the handler itself has no
     * enumerable flag. The target supplies the enumerated keys. */
    record_descriptor(f, NULL, descriptor_source(arg), 1);
    return;
  }
  if (method->kind != N_GET) {
    return;
  }
  if (!strcmp(method->text, "defineProperty")) {
    Node *key = descriptor_source(arg);
    if (arg->next) {
      record_descriptor(f, key && key->kind == N_STRING ? key->text : NULL, arg->next,
                        0);
    }
    return;
  }
  /* Both Object.create and Object.defineProperties take a descriptor map
   * as their second argument. Each named entry describes a separate member. */
  if (method->a->kind != N_NAME || strcmp(method->a->text, "Object") ||
      (strcmp(method->text, "defineProperties") && strcmp(method->text, "create"))) {
    return;
  }
  Node *map = descriptor_source(arg);
  if (!map || map->kind != N_OBJECT) {
    return;
  }
  for (Node *entry = map->items; entry; entry = entry->next) {
    if (entry->kind != N_PROPERTY || !entry->a || (entry->flags & F_SPREAD)) {
      continue;
    }
    Node *key = descriptor_source(entry->b);
    const char *name = !key ? entry->text : key->kind == N_STRING ? key->text : NULL;
    record_descriptor(f, name, entry->a, 0);
  }
}

static void find_accessors(Frontend *f, Node *n) {
  if (!n || n->kind >= N_TYPE_NAME || n->kind == N_TYPE || n->kind == N_INTERFACE) {
    return;
  }
  if (n->kind == N_CALL) {
    define_accessor(f, n);
  }
  Node *const parts[] = {n->a, n->b, n->c, n->d};
  for (int i = 0; i < 4; i++) {
    find_accessors(f, parts[i]);
  }
  for (Node *item = n->items; item; item = item->next) {
    find_accessors(f, item);
  }
}

/* A type need not show that a member is computed, so this looks at the names of all
 * accessors before the first module is checked. */
void frontend_find_accessors(Frontend *f) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->tree) {
      find_accessors(f, m->tree);
    }
  }
}

/* The next accessor from A on for a member NAME, or for any without a name. */
static Accessor *named_accessor(Accessor *a, const char *name, int writes) {
  while (a && (a->writes != writes || (name && a->name && strcmp(a->name, name)))) {
    a = a->next;
  }
  return a;
}

static Accessor *first_accessor(Frontend *f, const char *name, int writes) {
  return !name || (f->accessor_names & hashed_effect(1, name))
             ? named_accessor(f->accessors, name, writes)
             : NULL;
}

/* The name of the member that N reads, or NULL. */
static const char *member_name(const Node *n) {
  return n->kind == N_GET                               ? n->text
         : n->kind == N_INDEX && n->b->kind == N_STRING ? n->b->text
                                                        : NULL;
}

/* Whether the type that has the member N says that it is computed. */
static int typed_accessor(const Node *n) {
  Type *owner = n->kind == N_GET && !n->symbol ? n->a->type : NULL;
  for (Symbol *s = owner && owner->kind == ZX_OBJECT ? owner->properties : NULL; s;
       s = s->next) {
    if (!strcmp(s->name, n->text)) {
      return s->accessor || (s->declaration && s->declaration->kind == N_PROPERTY &&
                             s->declaration->c);
    }
  }
  return 0;
}

/* Whether reading the member N can run a getter, which can give another value each
 * time. */
static int runs_accessor(Frontend *f, const Node *n) {
  const char *name = member_name(n);
  return name && (typed_accessor(n) || first_accessor(f, name, 0));
}

/* Whether a value of type T converts without code of the program. */
static int plain_value(Type *t) {
  if (!t) {
    return 0;
  }
  if (t->kind == TYPE_UNION) {
    return plain_value(t->element) && plain_value(t->result);
  }
  int kind = t->kind == TYPE_LITERAL ? t->element->kind : t->kind;
  return kind == ZX_NUMBER || kind == ZX_STRING || kind == ZX_BOOLEAN ||
         kind == ZX_VOID || kind == ZX_NULL || kind == TYPE_BIGINT ||
         kind == TYPE_NEVER || kind == TYPE_SYMBOL;
}

static int library_type(const Type *t, const char *name) {
  return t && t->kind == ZX_OBJECT && t->name && !t->syntax && !strcmp(t->name, name);
}

/* Whether iterating over a value of type T runs no code of the program. */
int check_plain_items(const Type *t) {
  return t && (t->kind == ZX_ARRAY || frontend_kind((Type *)t) == ZX_STRING);
}

/* Whether a list spreads something whose iterator can be code of the program. */
static int spreads_code(const Node *n) {
  for (const Node *item = n->items; item; item = item->next) {
    if (item->kind == N_EMPTY && item->a && !check_plain_items(item->a->type)) {
      return 1;
    }
  }
  return 0;
}

/* The function that CALLEE names, also through constants. Gives the name in *NATIVE
 * where that is a function of a C unit. */
static Node *called_function(Node *callee, Symbol **native) {
  for (int i = 0; i < EFFECT_DEPTH; i++) {
    callee = frontend_reference(callee);
    Symbol *s = callee->kind == N_NAME || callee->kind == N_GET ? callee->symbol : NULL;
    s = s ? frontend_resolve(s) : NULL;
    Node *n = s ? s->declaration : callee;
    if (s && s->module && s->module->c99) {
      *native = s;
      return NULL;
    }
    if (!n || n->kind != N_BIND || !n->b || !(n->flags & F_CONST)) {
      return n && n->kind == N_FUNCTION && n->a && n->scope &&
                     !(n->flags & (F_GENERATOR | F_CLASS | F_AMBIENT | F_THUNK))
                 ? n
                 : NULL;
    }
    callee = n->b;
  }
  return NULL;
}

/* What a call of CALLEE can write, beside the variables of that function. */
static uint64_t function_effects(EffectScan *outer, Node *callee) {
  Symbol *native = NULL;
  Node *function = callee ? called_function(callee, &native) : NULL;
  if (native) {
    return c99_only_reads(native->module->c99, native->name) ? 0 : EFFECT_ANY;
  }
  Scope *scope = function ? function->scope : NULL;
  if (!scope || outer->depth == EFFECT_DEPTH) {
    return EFFECT_ANY;
  }
  if (!scope->measured) {
    EffectScan scan = {
        .frontend = outer->frontend, .function = scope, .depth = outer->depth + 1};
    scope->measured = -1;
    uint64_t effects = code_effects(&scan, function->a);
    for (Node *p = function->items; p; p = p->next) {
      effects |= code_effects(&scan, p);
    }
    scope->effects = effects;
    scope->measured = 1;
  }
  /* A call of itself does what the rest of the function does. */
  return scope->measured > 0        ? scope->effects
         : scope == outer->function ? 0
                                    : EFFECT_ANY;
}

/* What the getters of NAME can write, or with WRITES the setters. Without NAME, those
 * of every member, or with OWN of those that a spread reads. */
static uint64_t accessor_effects(EffectScan *scan, const char *name, int writes,
                                 int own) {
  uint64_t effects = 0;
  for (Accessor *a = first_accessor(scan->frontend, name, writes);
       a && effects != EFFECT_ANY; a = named_accessor(a->next, name, writes)) {
    effects |= !own || a->own ? function_effects(scan, a->function) : 0;
  }
  return effects;
}

/* What reading the member N, or with WRITES writing it, runs. */
static uint64_t access_effects(EffectScan *scan, const Node *n, int writes) {
  const char *name = member_name(n);
  if (n->kind == N_INDEX && !name) {
    Type *key = n->b->type;
    return !plain_value(key)                 ? EFFECT_ANY
           : frontend_kind(key) == ZX_NUMBER ? 0
                                             : accessor_effects(scan, NULL, writes, 0);
  }
  return first_accessor(scan->frontend, name, writes)
             ? accessor_effects(scan, name, writes, 0)
         : typed_accessor(n) ? EFFECT_ANY
                             : 0;
}

/* What taking apart a value of type SOURCE, or of an unknown one, with PATTERN runs. */
static uint64_t pattern_effects(EffectScan *scan, const Node *pattern,
                                const Type *source) {
  if (!pattern || (pattern->kind != N_ARRAY && pattern->kind != N_OBJECT)) {
    return 0;
  }
  uint64_t effects =
      pattern->kind == N_ARRAY && !pattern->plain_items && !check_plain_items(source)
          ? EFFECT_ANY
          : 0;
  for (const Node *part = pattern->items; part && effects != EFFECT_ANY;
       part = part->next) {
    if (pattern->kind == N_OBJECT) {
      effects |= part->flags & F_REST
                     ? accessor_effects(scan, NULL, 0, 1)
                     : accessor_effects(scan, part->c ? NULL : part->text, 0, 0);
    }
    effects |= part->kind == N_BIND ? pattern_effects(scan, part->a, NULL) : 0;
  }
  return effects;
}

/* The variable N, if it holds an object or array that is written in its declaration. */
static Symbol *own_object(const Node *n) {
  Symbol *s = n->kind == N_NAME && n->symbol ? frontend_resolve(n->symbol) : NULL;
  Node *decl = s ? s->declaration : NULL;
  Node *made = decl && decl->kind == N_BIND && (decl->flags & F_CONST) && decl->b
                   ? frontend_reference(decl->b)
                   : NULL;
  return made && (made->kind == N_ARRAY || made->kind == N_OBJECT) &&
                 enclosing_function(s->scope)
             ? s
             : NULL;
}

/* EFFECTS of a write to a member of OWNER. Nothing else reaches an object that this
 * call has just made, or that never goes elsewhere. */
static uint64_t member_effects(const EffectScan *scan, const Node *owner,
                               uint64_t effects) {
  Symbol *s = own_object(owner);
  return !s                                                                 ? effects
         : scan->function && enclosing_function(s->scope) == scan->function ? 0
         : s->shared & SHARED_VALUE                                         ? effects
                                    : variable_effect(owner->text);
}

static uint64_t write_effects(EffectScan *scan, Node *target) {
  target = frontend_reference(target);
  if (target->kind == N_ARRAY || target->kind == N_OBJECT) {
    uint64_t effects = 0;
    for (Node *part = target->items; part; part = part->next) {
      effects |= part->kind == N_BIND && part->a ? write_effects(scan, part->a) : 0;
    }
    return effects;
  }
  if (target->kind == N_NAME) {
    Symbol *s = target->symbol ? frontend_resolve(target->symbol) : NULL;
    int own = s && scan->function && enclosing_function(s->scope) == scan->function;
    return own ? 0 : variable_effect(target->text);
  }
  if ((target->kind != N_GET && target->kind != N_INDEX) ||
      library_type(target->a->type, "Signal")) {
    return EFFECT_ANY;
  }
  return access_effects(scan, target, 1) |
         member_effects(scan, target->a,
                        target->kind == N_GET ? name_effect(target->text)
                                              : key_effect(target->b));
}

/* What a call to a known function of the library can write. */
static uint64_t library_effects(EffectScan *scan, Node *n) {
  static const char *const quiet[] = {"Math.",           "Number.",  "Object.is",
                                      "Date.now",        "console.", "JSON.parse",
                                      "performance.now", "String."};
  static const char *const reads[] = {
      "Array.isArray", "Object.keys",   "Object.values", "Object.entries",
      "Object.hasOwn", "Object.freeze", "Array.from"};
  static const char *const tables[] = {"Map", "Set", "WeakMap", "WeakSet"};
  Node *callee = frontend_reference(n->a);
  int id = callee->kind == N_NAME ? frontend_builtin(callee) : -1;
  int plain = 1;
  size_t count = 0;
  for (Node *item = n->items; item; item = item->next, count++) {
    plain &= item->kind != N_EMPTY &&
             (plain_value(item->type) || library_type(item->type, "RegExp"));
  }
  if (callee->kind != N_GET) {
    int makes = (n->flags & F_CONSTRUCT) && id >= 0;
    int converts = id == ZX_BUILTIN_STRING || id == ZX_BUILTIN_NUMBER ||
                   id == ZX_BUILTIN_PARSE_INT || id == ZX_BUILTIN_PARSE_FLOAT ||
                   id == ZX_BUILTIN_BOOLEAN;
    return plain && (makes || converts) ? 0 : EFFECT_ANY;
  }
  Type *owner = callee->a->type;
  if (callee->a->kind == N_NAME && callee->a->symbol &&
      callee->a->symbol->builtin != -1) {
    const char *object = callee->a->text;
    size_t length = strlen(object);
    for (size_t i = 0; i < sizeof quiet / sizeof *quiet; i++) {
      if (plain && !strncmp(quiet[i], object, length) && quiet[i][length] == '.' &&
          (!quiet[i][length + 1] || !strcmp(quiet[i] + length + 1, callee->text)) &&
          (strcmp(object, "JSON") || count == 1)) {
        return 0;
      }
    }
    for (size_t i = 0; i < sizeof reads / sizeof *reads; i++) {
      if (!strncmp(reads[i], object, length) && reads[i][length] == '.' &&
          !strcmp(reads[i] + length + 1, callee->text) &&
          (strcmp(object, "Array") || count == 1) &&
          (strcmp(callee->text, "from") || check_plain_items(n->items->type))) {
        int values =
            !strcmp(callee->text, "values") || !strcmp(callee->text, "entries");
        return values ? accessor_effects(scan, NULL, 0, 1) : 0;
      }
    }
  }
  if (!owner) {
    return EFFECT_ANY;
  }
  if (plain_value(owner) || library_type(owner, "RegExp")) {
    return plain ? 0 : EFFECT_ANY;
  }
  if (strcmp(callee->text, "forEach")) {
    for (size_t i = 0; i < sizeof tables / sizeof *tables; i++) {
      if (library_type(owner, tables[i])) {
        return 0;
      }
    }
  }
  if (owner->kind != ZX_ARRAY) {
    return EFFECT_ANY;
  }
  if (!strcmp(callee->text, "join")) {
    return plain && plain_value(owner->element) ? 0 : EFFECT_ANY;
  }
  const ArrayMethod *method = frontend_array_method(callee->text);
  if (!method) {
    return EFFECT_ANY;
  }
  uint64_t effects = 0;
  if (method->arguments == ARRAY_VISITOR || method->arguments == ARRAY_REDUCER ||
      (method->arguments == ARRAY_COMPARATOR && count)) {
    effects = function_effects(scan, n->items);
  } else if (method->arguments == ARRAY_COMPARATOR && !plain_value(owner->element)) {
    return EFFECT_ANY;
  }
  return method->mutates
             ? effects | member_effects(scan, callee->a, name_effect("length"))
             : effects;
}

/* What evaluating N itself, beside its parts, can write. */
static uint64_t own_effects(EffectScan *scan, Node *n) {
  switch (n->kind) {
  case N_AWAIT:
  case N_YIELD:
  case N_JSX:
    return EFFECT_ANY;
  case N_CALL: {
    Symbol *native = NULL;
    if (spreads_code(n)) {
      return EFFECT_ANY;
    }
    return !(n->flags & F_CONSTRUCT) && (called_function(n->a, &native) || native)
               ? function_effects(scan, n->a)
               : library_effects(scan, n);
  }
  case N_GET:
  case N_INDEX:
    return access_effects(scan, n, 0);
  case N_FOR_OF:
    return check_plain_items(n->b->type) ? 0 : EFFECT_ANY;
  case N_BIND:
  case N_PARAM:
    return pattern_effects(scan, n->a, NULL);
  case N_OBJECT:
    for (const Node *part = n->items; part; part = part->next) {
      if (part->flags & F_SPREAD) {
        return accessor_effects(scan, NULL, 0, 1);
      }
    }
    return 0;
  case N_ARRAY:
    return spreads_code(n) ? EFFECT_ANY : 0;
  case N_UNARY:
  case N_POSTFIX: {
    const char *op = n->text;
    if (!strcmp(op, "typeof") || !strcmp(op, "!") || !strcmp(op, "void")) {
      return 0;
    }
    int writes = !strcmp(op, "++") || !strcmp(op, "--") || !strcmp(op, "delete");
    int plain = !strcmp(op, "delete") || plain_value(n->a->type);
    return !plain ? EFFECT_ANY : writes ? write_effects(scan, n->a) : 0;
  }
  case N_BINARY: {
    const char *op = n->text;
    int assigns = parse_assignment_operator(op);
    int logical = !strncmp(op, "&&", 2) || !strncmp(op, "||", 2) ||
                  !strncmp(op, "??", 2) || !strcmp(op, "=") || !strcmp(op, ",") ||
                  !strcmp(op, "===") || !strcmp(op, "!==") || !strcmp(op, "in") ||
                  !strcmp(op, "instanceof");
    int nothing = (!strcmp(op, "==") || !strcmp(op, "!=")) &&
                  (n->b->kind == N_NULL || n->b->kind == N_UNDEFINED);
    if (!logical && !nothing && !(plain_value(n->a->type) && plain_value(n->b->type))) {
      return EFFECT_ANY;
    }
    return assigns ? write_effects(scan, n->a) | pattern_effects(scan, n->a, n->b->type)
                   : 0;
  }
  default:
    return 0;
  }
}

/* Whether a break or continue can leave N, also where that only leaves a part of it. */
static int jumps(const Node *n) {
  if (!n || n->kind == N_FUNCTION || n->kind >= N_TYPE_NAME || n->kind == N_TYPE ||
      n->kind == N_INTERFACE) {
    return 0;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (jumps(item)) {
      return 1;
    }
  }
  return n->kind == N_BREAK || n->kind == N_CONTINUE || jumps(n->a) || jumps(n->b) ||
         jumps(n->c) || jumps(n->d);
}

static uint64_t code_effects(EffectScan *scan, Node *n) {
  if (!n || n->kind == N_FUNCTION || n->kind >= N_TYPE_NAME || n->kind == N_TYPE ||
      n->kind == N_INTERFACE || (scan->stays && n->kind == N_RETURN)) {
    return 0;
  }
  if (scan->stays && n->kind == N_BLOCK) {
    Node *last = n->items;
    while (last && last->next) {
      last = last->next;
    }
    if (last && (last->kind == N_RETURN || last->kind == N_THROW) && !jumps(n)) {
      return 0;
    }
  }
  int stays = scan->stays;
  scan->stays = stays && n->kind != N_TRY; /* The next part of a try goes on. */
  uint64_t effects = own_effects(scan, n);
  Node *const parts[] = {n->a, n->b, n->c, n->d};
  for (int i = 0; i < 4 && effects != EFFECT_ANY; i++) {
    effects |= code_effects(scan, parts[i]);
  }
  for (Node *item = n->items; item && effects != EFFECT_ANY; item = item->next) {
    effects |= code_effects(scan, item);
  }
  scan->stays = stays;
  return effects;
}

static uint64_t change_effects(Frontend *f, FlowChange *change) {
  Node *n = change->cause;
  if (!change->known) {
    int several = n && (n->kind == N_WHILE || n->kind == N_DO || n->kind == N_FOR ||
                        n->kind == N_FOR_OF || n->kind == N_FOR_IN ||
                        n->kind == N_TRY || n->kind == N_SWITCH || n->kind == N_BLOCK);
    EffectScan scan = {.frontend = f, .stays = several};
    change->effects = !n               ? EFFECT_ANY
                      : change->writes ? write_effects(&scan, n)
                      : several        ? code_effects(&scan, n)
                                       : own_effects(&scan, n);
    change->known = 1;
  }
  return change->effects;
}

/* Whether code that ran after SINCE, back to END, can write one of WANTED. */
static int written_since(Frontend *f, FlowChange *p, const FlowChange *end,
                         uint32_t since, uint64_t wanted, int *steps) {
  for (; p != end && p->at > since; p = p->previous) {
    if (++*steps > EFFECT_STEPS) {
      return 1;
    }
    if (p->left ? written_since(f, p->left, p->previous, since, wanted, steps) ||
                      written_since(f, p->right, p->previous, since, wanted, steps)
                : (change_effects(f, p) & wanted) != 0) {
      return 1;
    }
  }
  return 0;
}

/* The code CAUSE runs, or a value goes to CAUSE. */
void check_changes(Check *c, Node *cause, int writes) {
  Frontend *f = c->frontend;
  FlowChange *change = source_alloc(&f->arena, sizeof *change);
  *change = (FlowChange){.at = ++f->flow_clock,
                         .writes = writes,
                         .cause = cause,
                         .previous = f->flow_change};
  f->flow_change = change;
}

/* Notes what evaluating N, after its parts, can write. What a function does is known
 * only later, and a write that the flow follows needs no note. */
void check_effects(Check *c, Node *n) {
  int assigns = (n->kind == N_BINARY && parse_assignment_operator(n->text)) ||
                ((n->kind == N_UNARY || n->kind == N_POSTFIX) &&
                 (!strcmp(n->text, "++") || !strcmp(n->text, "--")));
  if (assigns && c->flow && c->flow->written && c->flow->expression == n->a) {
    assigns = 2;
  }
  EffectScan scan = {.frontend = c->frontend, .depth = EFFECT_DEPTH};
  uint64_t effects = own_effects(&scan, n);
  Node *target = assigns ? frontend_reference(n->a) : NULL;
  if (effects &&
      (effects == EFFECT_ANY || !target || (target->kind != N_NAME && assigns == 1))) {
    check_changes(c, n, 0);
  }
}

/* The branches LEFT and RIGHT, which both began after BEFORE, meet. */
void check_join_changes(Check *c, FlowChange *before, FlowChange *left,
                        FlowChange *right) {
  Frontend *f = c->frontend;
  f->flow_change = left == before ? right : left;
  if (left != before && right != before && left != right) {
    f->flow_change = source_alloc(&f->arena, sizeof *f->flow_change);
    *f->flow_change = (FlowChange){
        .at = ++f->flow_clock, .previous = before, .left = left, .right = right};
  }
}

/* The read N relies on what was known SINCE then. */
void check_doubt(Check *c, Node *n, uint32_t since, Symbol *name, Type *type) {
  int doubt = check_doubtful(c, n, since);
  if (!name) {
    n->narrowed = doubt != 0;
  }
  if (doubt) {
    Frontend *f = c->frontend;
    FlowDoubt *d = source_alloc(&f->arena, sizeof *d);
    *d = (FlowDoubt){n, f->flow_change, since, doubt == 2, name, type, f->doubts};
    f->doubts = d;
  }
}

/* Settles which reads can have another type than the checker found. */
int check_settle_doubts(Frontend *f) {
  int held = 0;
  for (FlowDoubt *d = f->doubts; d; d = d->next) {
    /* The last check of a read counts. */
    d->read = d->name || d->read->narrowed ? d->read : NULL;
  }
  for (FlowDoubt *d = f->doubts; d; d = d->next) {
    if (d->read) {
      d->read->narrowed = 0;
    }
  }
  for (FlowDoubt *d = f->doubts; d; d = d->next) {
    int steps = 0;
    if (!d->read || d->read->narrowed ||
        !(d->certain ||
          written_since(f, d->change, NULL, d->since, read_effects(d->read), &steps))) {
      continue;
    }
    held = 1;
    if (d->name) {
      d->name->held = d->name->held ? check_union(f, d->name->held, d->type) : d->type;
    } else {
      d->read->narrowed = 1;
    }
  }
  return held;
}

#endif
