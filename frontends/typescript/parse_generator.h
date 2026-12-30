/* A generator is an ordinary allocation function returning three closures.
 * Its program counter and locals live in the shared lexical frame. Each yield
 * returns one record and leaves the counter at a separate resume state, so a
 * sent value, return, or exception enters at the suspended expression. The
 * same control flow is used by the interpreter, native code and web runner. */
typedef struct {
  Node *at, *body, *locals, *dispatch, *tail;
  int states, async, delegates, temps;
  int python;     /* Python owns the request and rejects concurrent resumes. */
  int ecma_async; /* ECMAScript queues requests and awaits yielded values. */
} Generator;

/* Where `break NAME` and `continue NAME` go. */
typedef struct GeneratorLabel {
  const char *name;
  int exit, repeat;
  struct GeneratorLabel *outer;
} GeneratorLabel;

typedef struct {
  int handler, finish, exit, repeat;
  GeneratorLabel *labels;
} GeneratorFlow;

static Node *gen_node(Generator *g, int kind, const char *name) {
  Node *n = source_node(g->at->source, kind, g->at->start);
  n->text = name;
  return n;
}

static Node *gen_name(Generator *g, const char *name) {
  return gen_node(g, N_NAME, name);
}

static Node *gen_number(Generator *g, int value) {
  Node *n = gen_node(g, N_NUMBER, NULL);
  n->number = value;
  return n;
}

static Node *gen_block(Generator *g, Node *statements) {
  Node *n = gen_node(g, N_BLOCK, NULL);
  n->items = statements;
  return n;
}

static Node *gen_expr(Generator *g, Node *expr) {
  Node *n = gen_node(g, N_EXPR, NULL);
  n->a = expr;
  return n;
}

static Node *gen_assign(Generator *g, const char *name, Node *value) {
  Node *n = gen_node(g, N_BINARY, "=");
  n->a = gen_name(g, name);
  n->b = value;
  return gen_expr(g, n);
}

static Node *gen_test(Generator *g, int operation, Node *body) {
  Node *n = gen_node(g, N_IF, NULL);
  n->a = gen_node(g, N_BINARY, "===");
  n->a->a = gen_name(g, "#operation");
  n->a->b = gen_number(g, operation);
  n->b = gen_block(g, body);
  return n;
}

static void gen_local(Generator *g, const char *name, Node *value, Node *type) {
  Node *n = gen_node(g, N_VARIABLES, NULL);
  n->items = gen_node(g, N_BIND, NULL);
  n->items->a = gen_name(g, name);
  n->items->b = value;
  n->items->annotation = type ? type : gen_node(g, N_TYPE_NAME, "any");
  parse_append(&g->body->items, &g->locals, n);
}

static Node *gen_param(Generator *g, const char *name, const char *type) {
  Node *p = gen_node(g, N_PARAM, NULL);
  p->a = gen_name(g, name);
  p->annotation = gen_node(g, N_TYPE_NAME, type);
  return p;
}

static Node *gen_jump(Generator *g, int destination) {
  /* Internal edges go straight to the next case. Only suspension and dynamic
   * transfers (exception handlers and finalizers) need a stored #pc. */
  Node *jump = gen_node(g, N_CONTINUE, NULL);
  jump->flags |= F_GENERATOR;
  jump->number = destination;
  return jump;
}

static Node *gen_await(Generator *g, Node *value) {
  Node *wait = gen_node(g, N_AWAIT, NULL);
  wait->a = value;
  return wait;
}

/* Release the current input on every exit, including forwarded yield*.
 * Synchronous Python methods also share the dispatcher's protected call:
 * the running guard stays set while an exception transfers to a handler. */
static Node *gen_exit_step(Generator *g, Node *exit) {
  if (!g->python) {
    return exit;
  }
  Node *clear = gen_assign(g, "#sent", gen_node(g, N_UNDEFINED, NULL));
  Node *last = clear;
  if (!g->async) {
    last = clear->next = gen_assign(g, "#running", gen_node(g, N_BOOL, NULL));
  }
  last->next = exit;
  return clear;
}

static Node *gen_publish(Generator *g, int next) {
  Node *set = gen_assign(g, "#pc", gen_number(g, next));
  Node *ret = gen_node(g, N_RETURN, NULL);
  set->next = gen_exit_step(g, ret);
  ret->a = gen_node(g, N_OBJECT, NULL);
  Node *item = ret->a->items = gen_node(g, N_PROPERTY, "value");
  item->a = gen_name(g, "#result");
  item->next = gen_node(g, N_PROPERTY, "done");
  item->next->a = gen_node(g, N_BOOL, NULL);
  item->next->a->number = next == 0;
  return set;
}

static Node *gen_record(Generator *g, Node *value, int next) {
  if (!value) {
    value = gen_node(g, N_UNDEFINED, NULL);
  }
  if (g->ecma_async && next) {
    value = gen_await(g, value);
  }
  /* Evaluate first, so a throwing expression never leaves a resumable pc. */
  Node *save = gen_assign(g, "#result", value);
  if (next) {
    save->a->flags |= F_GENERATOR;
  }
  save->next = gen_publish(g, next);
  return save;
}

static Node *gen_complete(Generator *g, GeneratorFlow flow, Node *value) {
  if (!flow.finish) {
    return gen_record(g, value, 0);
  }
  Node *save = gen_assign(g, "#return", value ? value : gen_node(g, N_UNDEFINED, NULL));
  save->next = gen_jump(g, flow.finish);
  return save;
}

/* Resolve a return in the active exception region, before entering finally.
 * An already saved completion passes through subsequent finalizers as-is. */
static Node *gen_leave(Generator *g, GeneratorFlow flow, Node *value) {
  return gen_complete(g, flow, g->ecma_async && value ? gen_await(g, value) : value);
}

static Node *gen_throw(Generator *g, const char *name) {
  Node *n = gen_node(g, N_THROW, NULL);
  n->a = gen_name(g, name);
  return n;
}

static Node *gen_last(Node *n) {
  while (n->next) {
    n = n->next;
  }
  return n;
}

static Node *gen_labelled_steps(Generator *g, int state, Node *steps, int handler) {
  Node *label = gen_node(g, N_CASE, NULL);
  label->a = gen_number(g, state);
  Node *route = label->next = gen_assign(g, "#handler", gen_number(g, handler));
  route->next = steps;
  return label;
}

static void gen_case(Generator *g, int state, Node *steps, int handler) {
  parse_append(&g->dispatch->items, &g->tail,
               gen_labelled_steps(g, state, steps, handler));
}

/* The switch tests labels in order. Put suspension points before internal
 * states reached by direct jumps. The terminal state is already present,
 * and every entry ends in an explicit transfer, so none falls through. */
static void gen_entry(Generator *g, int state, Node *steps, int handler) {
  Node *entry = gen_labelled_steps(g, state, steps, handler);
  gen_last(entry)->next = g->dispatch->items;
  g->dispatch->items = entry;
}

static int gen_state(Generator *g, Node *steps, int handler) {
  int state = ++g->states;
  gen_case(g, state, steps, handler);
  return state;
}

/* The first next() argument is ignored. Subsequent requests arrive at the
 * yield point, inside the same catch/finally region as the original yield. */
static int gen_resume(Generator *g, int next, GeneratorFlow flow) {
  Node *fail = gen_test(g, 2, gen_throw(g, "#sent"));
  Node *close = fail->next = gen_test(g, 1, gen_leave(g, flow, gen_name(g, "#sent")));
  close->next = gen_jump(g, next);
  int state = ++g->states;
  gen_entry(g, state, fail, flow.handler);
  return state;
}

static Node *gen_get(Generator *g, const char *target, const char *key) {
  Node *n = gen_node(g, N_GET, key);
  n->a = gen_name(g, target);
  return n;
}

static Node *gen_call(Generator *g, Node *callee, Node *args) {
  Node *n = gen_node(g, N_CALL, NULL);
  n->a = callee;
  n->items = args;
  return n;
}

/* function.call(receiver, ...args) as the engine's own call with a receiver,
 * which needs no method of Function.prototype and which a program cannot
 * change. Generators call their iterators' methods this way. */
static Node *gen_call_this(Generator *g, const char *function, Node *receiver,
                           Node *args) {
  Node *list = gen_node(g, N_ARRAY, NULL);
  list->items = args;
  Node *callee = gen_name(g, function);
  callee->next = receiver;
  receiver->next = list;
  return gen_call(g, gen_get(g, "Iterator", "#call"), callee);
}

static Node *gen_missing(Generator *g, Node *method, Node *steps) {
  Node *n = gen_node(g, N_IF, NULL);
  n->a = gen_node(g, N_BINARY, "==");
  n->a->a = method;
  n->a->b = gen_node(g, N_NULL, NULL);
  n->b = gen_block(g, steps);
  return n;
}

static Node *gen_iterator_method(Generator *g, const char *symbol) {
  Node *iterator = gen_node(g, N_INDEX, NULL);
  iterator->a = gen_name(g, "#delegate");
  iterator->b = gen_get(g, "Symbol", symbol);
  return gen_assign(g, "#method", iterator);
}

/* Await the record only for an async iterator. A synchronous iterator may
 * return an object with an unrelated, observable `then` property. */
static Node *gen_delegate_result(Generator *g, Node *call, int async) {
  Node *save = gen_assign(g, "#result", call);
  Node *check = save;
  if (async) {
    Node *wait = save->next = gen_node(g, N_IF, NULL);
    wait->a = gen_node(g, N_UNARY, "!");
    wait->a->a = gen_name(g, "#sync");
    wait->b = gen_assign(g, "#result", gen_await(g, gen_name(g, "#result")));
    check = wait->next = gen_expr(g, gen_name(g, "#result"));
  }
  check->flags |= F_GENERATOR;
  return gen_block(g, save);
}

/* A missing throw method closes the delegate. A failed synchronous value
 * unwrap also closes it, but must preserve the original rejection. */
static Node *gen_delegate_close(Generator *g, int rejecting) {
  Node *read = gen_assign(g, "#method", gen_get(g, "#delegate", "return"));
  Node *present = read->next = gen_node(g, N_IF, NULL);
  present->a = gen_node(g, N_BINARY, "!=");
  present->a->a = gen_name(g, "#method");
  present->a->b = gen_node(g, N_NULL, NULL);
  Node *call = gen_call_this(g, "#method", gen_name(g, "#delegate"), NULL);
  present->b = gen_delegate_result(g, call, g->async && !rejecting);
  if (!rejecting) {
    return gen_block(g, read);
  }
  Node *ignore = gen_node(g, N_TRY, NULL);
  ignore->a = gen_block(g, read);
  ignore->c = gen_block(g, NULL);
  return ignore;
}

/* Read done and value once, inside the generator's exception region. Only
 * Async-from-Sync unwraps the value, including the final one. */
static Node *gen_async_delegate_step(Generator *g, Node *advance) {
  Node *done = advance->next = gen_assign(g, "#done", gen_get(g, "#result", "done"));
  Node *read = done->next = gen_assign(g, "#result", gen_get(g, "#result", "value"));
  Node *unwrap = read->next = gen_node(g, N_IF, NULL);
  unwrap->a = gen_name(g, "#sync");
  Node *attempt = unwrap->b = gen_node(g, N_TRY, NULL);
  attempt->a =
      gen_block(g, gen_assign(g, "#result", gen_await(g, gen_name(g, "#result"))));
  attempt->b = gen_name(g, "#rejection");
  Node *completed = gen_node(g, N_IF, NULL);
  completed->a = gen_name(g, "#done");
  completed->b = gen_throw(g, "#rejection");
  completed->next = gen_test(g, 1, gen_throw(g, "#rejection"));
  Node *close = completed->next->next = gen_delegate_close(g, 1);
  close->next = gen_throw(g, "#rejection");
  attempt->c = gen_block(g, completed);
  return unwrap;
}

/* The iterator's next method is captured once. A return or throw request
 * resolves the corresponding method at the time of the request. */
static int gen_delegate(Generator *g, Node *value, int next, GeneratorFlow flow) {
  if (!g->delegates) {
    gen_local(g, "#delegate", NULL, NULL);
    gen_local(g, "#advance", NULL, NULL);
    if (g->async) {
      gen_local(g, "#sync", NULL, NULL);
    }
    g->delegates = 1;
  }
  int resume = ++g->states;
  Node *method = gen_assign(g, "#method", gen_name(g, "#advance"));
  Node *close = gen_assign(g, "#method", gen_get(g, "#delegate", "return"));
  close->next =
      gen_missing(g, gen_name(g, "#method"), gen_leave(g, flow, gen_name(g, "#sent")));
  if (g->async) {
    /* A rejected return request resumes yield* as a throw instead. */
    Node *resolve = gen_node(g, N_TRY, NULL);
    resolve->a =
        gen_block(g, gen_assign(g, "#sent", gen_await(g, gen_name(g, "#sent"))));
    resolve->b = gen_name(g, "#reason");
    Node *fail = gen_assign(g, "#sent", gen_name(g, "#reason"));
    fail->next = gen_assign(g, "#operation", gen_number(g, 2));
    resolve->c = gen_block(g, fail);
    resolve->next = gen_test(g, 1, close);
    close = resolve;
  }
  method->next = gen_test(g, 1, close);
  Node *fail = gen_assign(g, "#method", gen_get(g, "#delegate", "throw"));
  Node *cleanup = gen_delegate_close(g, 0);
  cleanup->next = gen_node(g, N_THROW, NULL);
  cleanup->next->a = gen_call(g, gen_name(g, "TypeError"), NULL);
  fail->next = gen_missing(g, gen_name(g, "#method"), cleanup);
  method->next->next = gen_test(g, 2, fail);
  Node *step =
      gen_call_this(g, "#method", gen_name(g, "#delegate"), gen_name(g, "#sent"));
  Node *advance = method->next->next->next = gen_delegate_result(g, step, g->async);
  if (g->async) {
    advance = gen_async_delegate_step(g, advance);
  }
  Node *done = advance->next = gen_node(g, N_IF, NULL);
  done->a = g->async ? gen_name(g, "#done") : gen_get(g, "#result", "done");
  Node *finish = gen_assign(
      g, "#sent", g->async ? gen_name(g, "#result") : gen_get(g, "#result", "value"));
  finish->next = gen_test(g, 1, gen_complete(g, flow, gen_name(g, "#sent")));
  finish->next->next = gen_jump(g, next);
  done->b = gen_block(g, finish);
  if (g->async) {
    done->next = gen_publish(g, resume);
  } else {
    /* Only synchronous delegation forwards an unfinished record verbatim. */
    done->next = gen_assign(g, "#pc", gen_number(g, resume));
    Node *ret = gen_node(g, N_RETURN, NULL);
    ret->a = gen_name(g, "#result");
    done->next->next = gen_exit_step(g, ret);
  }
  gen_entry(g, resume, method, flow.handler);

  Node *open = gen_assign(g, "#delegate", value);
  Node *lookup = open->next =
      gen_iterator_method(g, g->async ? "asyncIterator" : "iterator");
  if (g->async) {
    Node *sync = gen_node(g, N_BINARY, "==");
    sync->a = gen_name(g, "#method");
    sync->b = gen_node(g, N_NULL, NULL);
    lookup = lookup->next = gen_assign(g, "#sync", sync);
    lookup = lookup->next = gen_node(g, N_IF, NULL);
    lookup->a = gen_name(g, "#sync");
    lookup->b = gen_iterator_method(g, "iterator");
  }
  Node *call = gen_call_this(g, "#method", gen_name(g, "#delegate"), NULL);
  Node *select = gen_assign(g, "#delegate", call);
  select->flags |= F_GENERATOR;
  if (!g->async || !frontend_javascript_source(g->at->source)) {
    /* Typed generators can expose next/throw/return directly. */
    Node *branch = gen_node(g, N_IF, NULL);
    branch->a = gen_name(g, "#method");
    branch->b = gen_block(g, select);
    branch->c = gen_missing(g, gen_get(g, "#delegate", "next"),
                            gen_assign(g, "#delegate",
                                       gen_call(g, gen_get(g, "Iterator", "#open"),
                                                gen_name(g, "#delegate"))));
    select = branch;
  }
  lookup->next = select;
  select->next = gen_assign(g, "#advance", gen_get(g, "#delegate", "next"));
  select->next->next = gen_assign(g, "#sent", gen_node(g, N_UNDEFINED, NULL));
  select->next->next->next = gen_assign(g, "#operation", gen_number(g, 0));
  select->next->next->next->next = gen_jump(g, resume);
  return gen_state(g, open, flow.handler);
}

/* Carry the declared yield and return contexts through the generated
 * state machine so that callback parameters and array elements are typed. */
static Node *gen_context(Generator *g, Node *site, Node *value, int returning,
                         int delegate) {
  Node *annotation = g->at->annotation;
  Node *type = NULL;
  if (annotation && annotation->kind == N_TYPE_NAME && annotation->items) {
    const char *protocol = annotation->text;
    if (!strncmp(protocol, "Async", 5)) {
      protocol += 5;
    }
    if (!strcmp(protocol, "Generator") || !strcmp(protocol, "Iterator") ||
        !strcmp(protocol, "Iterable") || !strcmp(protocol, "IterableIterator")) {
      type = returning ? annotation->items->next : annotation->items;
    }
  }
  if (delegate) {
    /* A delegated array gets contextual element types. An iterator method
     * or immediately invoked generator receives the entire protocol. */
    Node *source = gen_node(g, N_CAST, "as");
    source->flags |= F_GENERATOR | (g->async ? F_ASYNC : 0);
    source->start = value->start;
    source->a = value;
    if (type && value->kind == N_ARRAY) {
      value->flags |= F_GENERATOR | (g->async ? F_ASYNC : 0);
      source->annotation = gen_node(g, N_TYPE_ARRAY, NULL);
      source->annotation->a = type;
    } else if (type) {
      source->annotation =
          gen_node(g, N_TYPE_NAME, g->async ? "AsyncIterable" : "Iterable");
      source->annotation->items = type;
    } else {
      source->annotation = gen_node(g, N_TYPE_NAME, "any");
    }
    return source;
  }
  if (!type) {
    return value;
  }
  if (!value) {
    value = source_node(site->source, N_UNDEFINED, site->start);
  }
  Node *checked = gen_node(g, N_CAST, "satisfies");
  checked->start = returning ? site->start : value->start;
  if (g->async) {
    checked->flags |= F_ASYNC;
  }
  checked->a = value;
  checked->annotation = type;
  return checked;
}

static int gen_statement(Generator *, Node *, int, GeneratorFlow);

static int gen_suspends(Node *n);

static int gen_sequence(Generator *g, Node *list, int next, GeneratorFlow flow) {
  /* Compile the list backwards so every successor is known before its use. */
  Node *reverse = NULL;
  while (list) {
    Node *item = list;
    list = list->next;
    item->next = reverse;
    reverse = item;
  }
  while (reverse) {
    Node *item = reverse;
    reverse = item->next;
    item->next = NULL;
    /* Straight-line expressions before a yield share its entry and handler.
     * Keep their assignments visible to the checker up to suspension. */
    if (item->kind == N_EXPR && item->a->kind == N_YIELD && !item->a->text &&
        !gen_suspends(item->a->a)) {
      Node *value = gen_context(g, item->a, item->a->a, 0, 0);
      Node *steps = gen_record(g, value, gen_resume(g, next, flow));
      while (reverse && reverse->kind == N_EXPR && !gen_suspends(reverse->a)) {
        Node *before = reverse;
        reverse = before->next;
        before->next = steps;
        steps = before;
      }
      next = gen_state(g, steps, flow.handler);
    } else {
      next = gen_statement(g, item, next, flow);
    }
  }
  return next;
}

/* Each expression evaluated before suspension needs its own frame slot.
 * #sent is only valid until the next resume, even within a single expression. */
static const char *gen_temp(Generator *g) {
  char *name = source_alloc(g->at->source->arena, 48);
  snprintf(name, 48, "#temp%d", ++g->temps);
  gen_local(g, name, NULL, NULL);
  return name;
}

/* The parser encloses methods using super in a scoped_expression arrow.
 * Only its synthetic home initializer belongs to the enclosing generator. */
static Node *gen_home_literal(Node *n) {
  if (n->kind != N_CALL || n->items || !n->a || n->a->kind != N_FUNCTION ||
      !(n->a->flags & F_ARROW) || !n->a->a || n->a->a->kind != N_BLOCK) {
    return NULL;
  }
  Node *vars = n->a->a->items;
  Node *binding = vars && vars->kind == N_VARIABLES ? vars->items : NULL;
  if (!binding || !binding->a || binding->a->kind != N_NAME ||
      strncmp(binding->a->text, "[[Home", 6)) {
    return NULL;
  }
  return binding->b;
}

static int gen_suspends(Node *n) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  Node *home = gen_home_literal(n);
  if (home) {
    return gen_suspends(home);
  }
  if (n->kind == N_YIELD || gen_suspends(n->a) || gen_suspends(n->b) ||
      gen_suspends(n->c)) {
    return 1;
  }
  for (Node *item = n->items; item; item = item->next) {
    if (gen_suspends(item)) {
      return 1;
    }
  }
  return 0;
}

static Node *gen_spill(Generator *g, Node **slot) {
  Node *value = *slot;
  const char *name = gen_temp(g);
  *slot = gen_name(g, name);
  (*slot)->next = value->next;
  value->next = NULL;
  return gen_assign(g, name, value);
}

/* A parser-generated definition starts at the property, after its target.
 * A source call to Object.defineProperty starts before its arguments. */
static int gen_literal_definition(Node *n) {
  return n->kind == N_CALL && n->items && n->items->start < n->start &&
         n->a->kind == N_GET && n->a->a->kind == N_NAME &&
         !strcmp(n->a->a->text, "Object") &&
         (!strcmp(n->a->text, "defineProperty") ||
          !strcmp(n->a->text, "defineProperties"));
}

static Node *gen_literal_operand(Generator *g, Node **slot) {
  switch ((*slot)->kind) {
  case N_FUNCTION:
  case N_BOOL:
  case N_NUMBER:
  case N_STRING:
  case N_NULL:
  case N_UNDEFINED:
    return NULL;
  default:
    return gen_spill(g, slot);
  }
}

/* Keep method creation and descriptor definitions inside the literal, so
 * each evaluation still captures its own home object. Only the keys and
 * initializers can suspend. The parser wraps computed keys in ToPropertyKey. */
static Node *gen_literal(Generator *g, Node *object) {
  Node *steps = NULL, *tail = NULL;
  if (object->kind == N_CAST) {
    return gen_literal(g, object->a);
  }
  if (object->kind == N_CALL) {
    /* literal_accessors builds a chain of defineProperty(target, key,
     * descriptor) and defineProperties(target, spread descriptors). */
    parse_append(&steps, &tail, gen_literal(g, object->items));
    Node **argument = &object->items->next;
    parse_append(&steps, &tail, gen_literal_operand(g, argument));
    object = (*argument)->next;
    if (!object) {
      return steps;
    }
  }
  if (object->b) {
    /* The prototype setter wraps all definitions preceding __proto__. */
    parse_append(&steps, &tail, gen_literal(g, object->a));
    parse_append(&steps, &tail, gen_literal_operand(g, &object->b));
    return steps;
  }
  for (Node *item = object->items; item; item = item->next) {
    if (item->b) {
      parse_append(&steps, &tail, gen_literal_operand(g, &item->b));
    }
    if (item->flags & F_SPREAD) {
      /* Copy now, including getter calls and enumeration. The final spread
       * reads only data properties of this private snapshot. */
      if (gen_suspends(item->a)) {
        parse_append(&steps, &tail, gen_spill(g, &item->a));
      }
      Node *copy = gen_node(g, N_OBJECT, NULL);
      copy->items = gen_node(g, N_PROPERTY, "");
      copy->items->flags = item->flags;
      copy->items->a = item->a;
      item->a = copy;
    }
    parse_append(&steps, &tail, gen_literal_operand(g, &item->a));
  }
  return steps;
}

static Node *gen_pattern_op(Generator *g, const char *operation, const char *name) {
  Node *op = gen_node(g, N_UNARY, operation);
  op->a = gen_name(g, name);
  return op;
}

/* Normal completion and generator return propagate a close failure. During
 * throw unwinding, save the original error and discard any close failure.
 * PatternClose clears the record before looking up return. */
static Node *gen_pattern_region(Generator *g, const char *record, Node *body) {
  Node *region = gen_node(g, N_TRY, NULL);
  region->a = gen_block(g, body);
  const char *error = gen_temp(g);
  Node *save = gen_assign(g, error, gen_name(g, "#exception"));
  Node *ignore = save->next = gen_node(g, N_TRY, NULL);
  ignore->a = gen_block(g, gen_expr(g, gen_pattern_op(g, "[[PatternClose]]", record)));
  ignore->c = gen_block(g, NULL);
  ignore->next = gen_throw(g, error);
  region->c = gen_block(g, save);
  region->d = gen_block(g, gen_expr(g, gen_pattern_op(g, "[[PatternClose]]", record)));
  return region;
}

/* Resolve each destination before advancing the iterator or reading a
 * property. A nested pattern instead starts after the value and default. */
static Node *gen_pattern(Generator *g, Node *pattern, const char *source) {
  Node *steps = NULL, *tail = NULL, *excluded = NULL, *last = NULL;
  const char *record = pattern->kind == N_ARRAY ? gen_temp(g) : NULL;
  for (Node *b = pattern->items; b; b = b->next) {
    Node *target = b->a;
    if (b->c) {
      Node *key = gen_node(g, N_UNARY, "[[ToPropertyKey]]");
      key->a = b->c;
      b->c = key;
      parse_append(&steps, &tail, gen_spill(g, &b->c));
    }
    if (target && (target->kind == N_GET || target->kind == N_INDEX)) {
      parse_append(&steps, &tail, gen_spill(g, &target->a));
      if (target->kind == N_INDEX) {
        parse_append(&steps, &tail, gen_spill(g, &target->b));
      }
    }
    Node *read;
    if (record) {
      read = gen_pattern_op(g, "[[PatternStep]]", record);
      read->flags = b->flags & F_REST;
      if (b->kind == N_EMPTY) {
        read->flags |= F_OMITTED;
        parse_append(&steps, &tail, gen_expr(g, read));
        continue;
      }
    } else if (b->flags & F_REST) {
      read = gen_pattern_op(g, "[[PatternObjectRest]]", source);
      read->items = excluded;
    } else {
      read = gen_get(g, source, b->text);
      Node *key = gen_node(g, N_BIND, b->text);
      if (b->c) {
        read->kind = N_INDEX;
        read->b = b->c;
        key->c = gen_name(g, b->c->text);
      }
      parse_append(&excluded, &last, key);
    }
    const char *item = gen_temp(g);
    parse_append(&steps, &tail, gen_assign(g, item, read));
    if (b->b) {
      Node *missing = gen_node(g, N_IF, NULL);
      missing->a = gen_node(g, N_BINARY, "===");
      missing->a->a = gen_name(g, item);
      missing->a->b = gen_node(g, N_UNDEFINED, NULL);
      missing->b = gen_assign(g, item, b->b);
      parse_append(&steps, &tail, missing);
    }
    Node *write = gen_node(g, N_BINARY, "=");
    write->a = target;
    write->b = gen_name(g, item);
    parse_append(&steps, &tail, gen_expr(g, write));
  }
  if (record) {
    Node *open =
        gen_assign(g, record, gen_pattern_op(g, "[[PatternIterator]]", source));
    open->next = gen_pattern_region(g, record, steps);
    return open;
  }
  Node *check = gen_expr(g, gen_pattern_op(g, "[[RequireObjectCoercible]]", source));
  check->next = steps;
  return check;
}

/* Split only the operands that must be completed before resuming the
 * enclosing expression. Recursing through gen_statement keeps injected
 * throws and returns in the same exception region as the original yield. */
static Node *gen_operands(Generator *g, Node **slot) {
  Node *value = *slot;
  if (!value || !gen_suspends(value)) {
    return NULL;
  }
  Node *home = gen_home_literal(value);
  if (home || gen_literal_definition(value)) {
    return gen_literal(g, home ? home : value);
  }
  switch (value->kind) {
  case N_YIELD:
  case N_UNARY:
  case N_CAST:
  case N_AWAIT:
  case N_GET:
    return gen_suspends(value->a) ? gen_spill(g, &value->a) : NULL;
  case N_BINARY:
    if (!strcmp(value->text, "&&") || !strcmp(value->text, "||") ||
        !strcmp(value->text, "??")) {
      Node *save = gen_spill(g, &value->a);
      Node *branch = save->next = gen_node(g, N_IF, NULL);
      branch->a = value->a;
      if (!strcmp(value->text, "||")) {
        branch->a = gen_node(g, N_UNARY, "!");
        branch->a->a = value->a;
      } else if (!strcmp(value->text, "??")) {
        branch->a = gen_node(g, N_BINARY, "==");
        branch->a->a = value->a;
        branch->a->b = gen_node(g, N_NULL, NULL);
      }
      branch->b = gen_assign(g, value->a->text, value->b);
      *slot = gen_name(g, value->a->text);
      return save;
    }
    if (!strcmp(value->text, "=")) {
      Node *target = value->a;
      if ((target->kind == N_ARRAY || target->kind == N_OBJECT) &&
          gen_suspends(target)) {
        Node *save = gen_spill(g, &value->b);
        save->next = gen_pattern(g, target, value->b->text);
        *slot = value->b;
        return save;
      }
      Node *head = NULL, *tail = NULL;
      if (target->kind == N_GET || target->kind == N_INDEX) {
        parse_append(&head, &tail, gen_spill(g, &target->a));
        if (target->kind == N_INDEX) {
          parse_append(&head, &tail, gen_spill(g, &target->b));
        }
      }
      if (gen_suspends(value->b)) {
        parse_append(&head, &tail, gen_spill(g, &value->b));
      }
      return head;
    }
    size_t length = strlen(value->text);
    if (length > 1 && value->text[length - 1] == '=' && !strchr("=!", *value->text) &&
        strcmp(value->text, "<=") && strcmp(value->text, ">=")) {
      /* A suspension on the right must not re-read the old value, resolve
       * the receiver again, or repeat a computed key's conversion. */
      Node *target = value->a, *head = NULL, *tail = NULL;
      if (target->kind == N_GET || target->kind == N_INDEX) {
        parse_append(&head, &tail, gen_spill(g, &target->a));
        if (target->kind == N_INDEX) {
          Node *key = gen_node(g, N_UNARY, "[[ToPropertyKey]]");
          key->a = target->b;
          target->b = key;
          parse_append(&head, &tail, gen_spill(g, &target->b));
        }
      }
      const char *saved = gen_temp(g);
      /* Later spills may rewrite the assignment's operand slots. */
      Node *read = gen_node(g, target->kind, target->text);
      *read = *target;
      parse_append(&head, &tail, gen_assign(g, saved, read));
      const char *op = source_text(value->source->arena, value->text, length - 1);
      if (!strcmp(op, "&&") || !strcmp(op, "||") || !strcmp(op, "??")) {
        Node *write = gen_node(g, N_BINARY, "=");
        write->a = target;
        write->b = value->b;
        value->text = op;
        value->a = gen_name(g, saved);
        value->b = write;
      } else {
        Node *combine = gen_node(g, N_BINARY, op);
        combine->a = gen_name(g, saved);
        combine->b = value->b;
        value->text = "=";
        value->b = combine;
      }
      return head;
    }
    /* fall through */
  case N_INDEX: {
    Node *left = gen_spill(g, &value->a);
    if (gen_suspends(value->b)) {
      left->next = gen_spill(g, &value->b);
    }
    return left;
  }
  case N_CONDITIONAL: {
    const char *result = gen_temp(g);
    Node *branch = gen_node(g, N_IF, NULL);
    branch->a = value->a;
    branch->b = gen_assign(g, result, value->b);
    branch->c = gen_assign(g, result, value->c);
    *slot = gen_name(g, result);
    return branch;
  }
  case N_OBJECT:
    return gen_literal(g, value);
  case N_ARRAY:
  case N_CALL: {
    Node *steps = NULL, *tail = NULL;
    Node **item = &value->items;
    if (value->kind == N_CALL) {
      Node *callee = value->a;
      if (!(value->flags & F_CONSTRUCT) &&
          (callee->kind == N_GET || callee->kind == N_INDEX)) {
        parse_append(&steps, &tail, gen_spill(g, &callee->a));
        parse_append(&steps, &tail, gen_spill(g, &value->a));
        value->a = gen_get(g, value->a->text, "call");
        Node *self = gen_name(g, callee->a->text);
        self->next = value->items;
        value->items = self;
        item = &self->next;
      } else if (callee->kind != N_NAME || strcmp(callee->text, "import")) {
        parse_append(&steps, &tail, gen_spill(g, &value->a));
      }
    }
    Node *last = NULL;
    for (Node *arg = *item; arg; arg = arg->next) {
      if (gen_suspends(arg)) {
        last = arg;
      }
    }
    while (last && *item) {
      Node *arg = *item;
      if (!(arg->flags & F_OMITTED)) {
        parse_append(&steps, &tail,
                     gen_spill(g, arg->flags & F_SPREAD ? &arg->a : item));
      }
      if (arg == last) {
        break;
      }
      item = &(*item)->next;
    }
    return steps;
  }
  default:
    return NULL;
  }
}

/* Leaves a loop before its source has ended. SYNC names the variable that says whether
 * a `for await` reads an ordinary iterator, whose return has nothing to await. When an
 * error leaves the loop, that error stays the one that is thrown. */
static int gen_close_iterator(Generator *g, const char *iterator, const char *sync,
                              Node *completion, int failed, int handler) {
  const char *close = gen_temp(g);
  Node *save = gen_assign(g, close, gen_get(g, iterator, "return"));
  Node *branch = save->next = gen_node(g, N_IF, NULL);
  branch->a = gen_name(g, close);
  Node *call = gen_call_this(g, close, gen_name(g, iterator), NULL);
  Node *ended = gen_assign(g, close, call);
  branch->b = gen_block(g, ended);
  if (sync) {
    Node *wait = ended->next = gen_node(g, N_IF, NULL);
    wait->a = gen_node(g, N_UNARY, "!");
    wait->a->a = gen_name(g, sync);
    wait->b = gen_assign(g, close, gen_await(g, gen_name(g, close)));
    ended = wait;
  }
  if (failed) {
    Node *ignore = gen_node(g, N_TRY, NULL);
    ignore->a = gen_block(g, save);
    ignore->c = gen_block(g, NULL);
    save = branch = ignore;
  } else {
    ended->next = gen_expr(g, gen_name(g, close));
    ended->next->flags |= F_GENERATOR; /* an object, or a TypeError */
  }
  branch->next = completion;
  return gen_state(g, save, handler);
}

/* Opens the source of a `for await`: its async iterator, or else its ordinary one. */
static Node *gen_open_async(Generator *g, const char *iterator, const char *sync,
                            Node *source) {
  const char *method = gen_temp(g);
  Node *open = gen_assign(g, iterator, source);
  Node *lookup = gen_node(g, N_INDEX, NULL);
  lookup->a = gen_name(g, iterator);
  lookup->b = gen_get(g, "Symbol", "asyncIterator");
  Node *save = open->next = gen_assign(g, method, lookup);
  Node *missing = gen_node(g, N_BINARY, "==");
  missing->a = gen_name(g, method);
  missing->b = gen_node(g, N_NULL, NULL);
  save = save->next = gen_assign(g, sync, missing);
  Node *branch = save->next = gen_node(g, N_IF, NULL);
  branch->a = gen_name(g, sync);
  branch->b = gen_assign(
      g, iterator, gen_call(g, gen_get(g, "Iterator", "#open"), gen_name(g, iterator)));
  Node *call =
      gen_assign(g, iterator, gen_call_this(g, method, gen_name(g, iterator), NULL));
  call->flags |= F_GENERATOR;
  branch->c = gen_block(g, call);
  return open;
}

/* Whether N has a jump of KIND that leaves it: to LABEL, or else to the nearest loop.
 */
static int gen_leaves(const Node *n, int kind, const char *label) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  if (n->kind == kind) {
    return label ? n->text && !strcmp(n->text, label) : !n->text;
  }
  if (!label && (n->kind == N_FOR || n->kind == N_FOR_OF || n->kind == N_FOR_IN ||
                 n->kind == N_WHILE || n->kind == N_DO ||
                 (n->kind == N_SWITCH && kind == N_BREAK))) {
    return 0;
  }
  if (gen_leaves(n->a, kind, label) || gen_leaves(n->b, kind, label) ||
      gen_leaves(n->c, kind, label) || gen_leaves(n->d, kind, label)) {
    return 1;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (gen_leaves(item, kind, label)) {
      return 1;
    }
  }
  return 0;
}

static GeneratorLabel *gen_label(Generator *g, const char *name, int exit, int repeat,
                                 GeneratorLabel *outer) {
  GeneratorLabel *label = outer;
  if (name) {
    label = source_alloc(g->at->source->arena, sizeof *label);
    *label = (GeneratorLabel){name, exit, repeat, outer};
  }
  return label;
}

typedef struct {
  const char *iterator, *sync, *route;
  int finish, handler;
} GeneratorExit;

/* A state that closes the iterator, or runs the finally block, and then goes to TARGET.
 */
static int gen_exit(Generator *g, const GeneratorExit *way, int target) {
  if (way->iterator) {
    return gen_close_iterator(g, way->iterator, way->sync, gen_jump(g, target), 0,
                              way->handler);
  }
  Node *set = gen_assign(g, way->route, gen_number(g, target));
  set->next = gen_jump(g, way->finish);
  return gen_state(g, set, way->handler);
}

/* The labels as BODY sees them, whose jumps have to go through WAY first. */
static GeneratorLabel *gen_exit_labels(Generator *g, const GeneratorExit *way,
                                       const Node *body, GeneratorLabel *labels) {
  if (!labels) {
    return NULL;
  }
  GeneratorLabel *outer = gen_exit_labels(g, way, body, labels->outer);
  int exit = gen_leaves(body, N_BREAK, labels->name) ? gen_exit(g, way, labels->exit)
                                                     : labels->exit;
  int repeat = labels->repeat && gen_leaves(body, N_CONTINUE, labels->name)
                   ? gen_exit(g, way, labels->repeat)
                   : labels->repeat;
  return gen_label(g, labels->name, exit, repeat, outer);
}

static Node *gen_pattern_assign(Generator *, Node *, Node *);

static int gen_for_of(Generator *g, Node *n, int next, GeneratorFlow flow) {
  const char *iterator = gen_temp(g), *advance = gen_temp(g), *record = gen_temp(g);
  const char *sync = n->flags & F_ASYNC ? gen_temp(g) : NULL;
  int loop = ++g->states;
  GeneratorFlow inner = flow;
  inner.repeat = loop;
  inner.exit =
      gen_close_iterator(g, iterator, sync, gen_jump(g, next), 0, flow.handler);
  inner.finish = gen_close_iterator(g, iterator, sync,
                                    gen_complete(g, flow, gen_name(g, "#return")), 0,
                                    flow.handler);
  inner.handler = gen_close_iterator(g, iterator, sync, gen_throw(g, "#exception"), 1,
                                     flow.handler);
  GeneratorExit way = {.iterator = iterator, .sync = sync, .handler = flow.handler};
  inner.labels = gen_label(g, n->text, inner.exit, loop,
                           gen_exit_labels(g, &way, n->d, flow.labels));
  int body = gen_statement(g, n->d, loop, inner);
  gen_last(n->a->items)->b = sync ? gen_name(g, record) : gen_get(g, record, "value");
  body = gen_statement(g, n->a, body, inner);
  Node *step =
      gen_assign(g, record, gen_call_this(g, advance, gen_name(g, iterator), NULL));
  Node *branch = gen_node(g, N_IF, NULL);
  branch->a = gen_get(g, record, "done");
  branch->b = gen_block(g, gen_jump(g, next));
  if (sync) {
    /* An async iterator promises the record, an ordinary one may hold a promise as the
     * value. A promise that fails closes the ordinary iterator. */
    Node *wait = step->next = gen_node(g, N_IF, NULL);
    wait->a = gen_node(g, N_UNARY, "!");
    wait->a->a = gen_name(g, sync);
    wait->b = gen_assign(g, record, gen_await(g, gen_name(g, record)));
    Node *check = wait->next = gen_expr(g, gen_name(g, record));
    check->flags |= F_GENERATOR;
    check->next = branch;
    Node *unwrap = gen_node(g, N_IF, NULL);
    unwrap->a = gen_name(g, sync);
    unwrap->b = gen_assign(g, record, gen_await(g, gen_name(g, record)));
    unwrap->next = gen_jump(g, body);
    Node *read = gen_assign(g, record, gen_get(g, record, "value"));
    read->next = gen_jump(g, gen_state(g, unwrap, inner.handler));
    branch->c = gen_block(g, read);
  } else {
    step->next = branch;
    branch->c = gen_block(g, gen_jump(g, body));
  }
  gen_case(g, loop, step, flow.handler);
  Node *open = sync ? gen_open_async(g, iterator, sync, n->b)
                    : gen_assign(g, iterator,
                                 gen_call(g, gen_get(g, "Iterator", "#open"), n->b));
  Node *last = gen_last(open)->next =
      gen_assign(g, advance, gen_get(g, iterator, "next"));
  last->next = gen_jump(g, loop);
  return gen_state(g, open, flow.handler);
}

/* A loop over property names that suspends lists the names first. A name whose property
 * is gone when its turn comes is left out, as in an ordinary loop. */
static int gen_for_in(Generator *g, Node *n, int next, GeneratorFlow flow) {
  const char *object = gen_temp(g), *names = gen_temp(g), *index = gen_temp(g);
  const char *name = gen_temp(g);
  int loop = ++g->states;
  GeneratorFlow inner = flow;
  inner.exit = next;
  inner.repeat = loop;
  inner.labels = gen_label(g, n->text, next, loop, flow.labels);
  int body = gen_statement(g, n->d, loop, inner);
  gen_last(n->a->items)->b = gen_name(g, name);
  body = gen_statement(g, n->a, body, inner);

  Node *step = gen_node(g, N_IF, NULL);
  step->a = gen_node(g, N_BINARY, ">=");
  step->a->a = gen_name(g, index);
  step->a->b = gen_get(g, names, "length");
  step->b = gen_block(g, gen_jump(g, next));
  Node *read = gen_node(g, N_INDEX, NULL);
  read->a = gen_name(g, names);
  read->b = gen_name(g, index);
  Node *take = step->next = gen_assign(g, name, read);
  Node *more = gen_node(g, N_BINARY, "+");
  more->a = gen_name(g, index);
  more->b = gen_number(g, 1);
  take = take->next = gen_assign(g, index, more);
  Node *gone = take->next = gen_node(g, N_IF, NULL);
  Node *text = gen_node(g, N_UNARY, "typeof");
  text->a = gen_name(g, object);
  gone->a = gen_node(g, N_BINARY, "&&");
  gone->a->a = gen_node(g, N_BINARY, "!==");
  gone->a->a->a = text;
  gone->a->a->b = gen_node(g, N_STRING, "string");
  gone->a->a->b->text_length = 6;
  gone->a->b = gen_node(g, N_UNARY, "!");
  gone->a->b->a = gen_node(g, N_BINARY, "in");
  gone->a->b->a->a = gen_name(g, name);
  gone->a->b->a->b = gen_name(g, object);
  gone->b = gen_block(g, gen_jump(g, loop));
  gone->next = gen_jump(g, body);
  gen_case(g, loop, step, flow.handler);

  const char *key = "#key";
  Node *list = gen_node(g, N_FOR_IN, NULL);
  list->a = gen_node(g, N_VARIABLES, NULL);
  list->a->flags = F_CONST;
  list->a->items = gen_node(g, N_BIND, NULL);
  list->a->items->a = gen_name(g, key);
  list->b = gen_name(g, object);
  Node *place = gen_node(g, N_INDEX, NULL);
  place->a = gen_name(g, names);
  place->b = gen_get(g, names, "length");
  list->d = gen_block(g, gen_pattern_assign(g, place, gen_name(g, key)));
  Node *start = gen_assign(g, names, gen_node(g, N_ARRAY, NULL));
  start->next = gen_assign(g, index, gen_number(g, 0));
  start->next->next = list;
  list->next = gen_jump(g, loop);
  return gen_statement(g, gen_assign(g, object, n->b),
                       gen_state(g, start, flow.handler), flow);
}

/* Every name of a pattern lives in the generator's frame. */
static void gen_pattern_locals(Generator *g, Node *pattern, int flags) {
  if (pattern->kind == N_NAME) {
    gen_local(g, pattern->text, NULL, NULL);
    g->locals->flags |= flags;
    return;
  }
  for (Node *b = pattern->items; b; b = b->next) {
    if (b->kind != N_EMPTY) {
      gen_pattern_locals(g, b->a, flags);
    }
  }
}

static Node *gen_pattern_assign(Generator *g, Node *pattern, Node *value) {
  Node *write = gen_node(g, N_BINARY, "=");
  write->a = pattern;
  write->b = value;
  return gen_expr(g, write);
}

/* Whether a switch has to be split: it suspends, or jumps past itself. */
static int gen_switch_leaves(const Node *n) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  if (n->kind == N_YIELD || n->kind == N_RETURN || n->kind == N_CONTINUE ||
      (n->kind == N_BREAK && n->text) || gen_switch_leaves(n->a) ||
      gen_switch_leaves(n->b) || gen_switch_leaves(n->c) || gen_switch_leaves(n->d)) {
    return 1;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (gen_switch_leaves(item)) {
      return 1;
    }
  }
  return 0;
}

#include "parse_generator_scopes.h"

/* The clauses run into each other, so they are built backwards like a sequence. The
 * tests come first, in their order, and the default clause applies when none matches.
 */
static int gen_switch(Generator *g, Node *n, int next, GeneratorFlow flow) {
  const char *value = gen_temp(g);
  GeneratorFlow inner = flow;
  inner.exit = next;
  inner.labels = gen_label(g, n->text, next, 0, flow.labels);
  Node *reverse = NULL;
  for (Node *item = n->b->items, *after; item; item = after) {
    after = item->next;
    item->next = reverse;
    reverse = item;
  }
  Node *tests = NULL;
  int body = next, none = next;
  for (Node *item = reverse, *after; item; item = after) {
    after = item->next;
    item->next = NULL;
    if (item->kind != N_CASE) {
      body = gen_statement(g, item, body, inner);
    } else if (!item->a) {
      none = body;
    } else {
      Node *test = gen_node(g, N_IF, NULL);
      test->a = gen_node(g, N_BINARY, "===");
      test->a->a = gen_name(g, value);
      test->a->b = item->a;
      test->b = gen_block(g, gen_jump(g, body));
      test->next = tests;
      tests = test;
    }
  }
  reverse = NULL;
  for (Node *test = tests, *after; test; test = after) {
    after = test->next;
    test->next = reverse;
    reverse = test;
  }
  for (Node *test = reverse, *after; test; test = after) {
    after = test->next;
    test->next = NULL;
    Node *before = gen_suspends(test->a->b) ? gen_spill(g, &test->a->b) : NULL;
    test->c = gen_block(g, gen_jump(g, none));
    none = gen_state(g, test, flow.handler);
    if (before) {
      none = gen_statement(g, before, none, flow);
    }
  }
  return gen_statement(g, gen_assign(g, value, n->a), none, flow);
}

static int gen_statement(Generator *g, Node *n, int next, GeneratorFlow flow) {
  if (!n) {
    return next;
  }
  if (gen_whole(n)) {
    n->next = gen_jump(g, next);
    return gen_state(g, n, flow.handler);
  }
  switch (n->kind) {
  case N_BLOCK:
    flow.labels = gen_label(g, n->text, next, 0, flow.labels);
    return gen_sequence(g, n->items, next, flow);
  case N_SWITCH:
    if (!gen_suspends(n->a) && !gen_switch_leaves(n->b)) {
      break; /* It fits into one state. */
    }
    return gen_switch(g, n, next, flow);
  case N_VARIABLES: {
    Node *head = NULL, *tail = NULL;
    for (Node *b = n->items; b; b = b->next) {
      if (b->a->kind != N_NAME) {
        gen_pattern_locals(g, b->a, n->flags & F_VAR);
        if (b->b) {
          parse_append(&head, &tail, gen_pattern_assign(g, b->a, b->b));
        }
        continue;
      }
      Node *type = b->annotation;
      if (!type && b->b && b->b->kind == N_OBJECT && !gen_suspends(b->b) &&
          !frontend_javascript_source(n->source)) {
        /* The initializer stays in its state. Keep its structural type on
         * the frame slot without evaluating the expression twice. */
        type = gen_node(g, N_TYPE_INITIALIZER, NULL);
        type->a = b->b;
      }
      gen_local(g, b->a->text, NULL, type);
      if (!type && b->b && b->b->kind == N_YIELD && !b->b->text && !g->python) {
        /* The frame slot outlives the state that consumes the next input. */
        g->locals->items->flags |= F_GENERATOR | F_DEFINITE;
      }
      g->locals->flags |= n->flags & F_VAR;
      if (b->b) {
        parse_append(&head, &tail, gen_assign(g, b->a->text, b->b));
      }
    }
    return gen_sequence(g, head, next, flow);
  }
  case N_FUNCTION:
    parse_append(&g->body->items, &g->locals, n);
    return next;
  case N_IF: {
    if (gen_suspends(n->a)) {
      Node *suspend = gen_spill(g, &n->a);
      next = gen_statement(g, n, next, flow);
      return gen_statement(g, suspend, next, flow);
    }
    int yes = gen_statement(g, n->b, next, flow);
    int no = gen_statement(g, n->c, next, flow);
    n->b = gen_block(g, gen_jump(g, yes));
    n->c = gen_block(g, gen_jump(g, no));
    return gen_state(g, n, flow.handler);
  }
  case N_FOR_OF:
    return gen_for_of(g, n, next, flow);
  case N_FOR_IN:
    return gen_for_in(g, n, next, flow);
  case N_DO:
  case N_WHILE:
  case N_FOR: {
    int loop = ++g->states;
    GeneratorFlow inner = flow;
    inner.exit = next;
    inner.repeat = n->kind == N_FOR && n->c
                       ? gen_statement(g, gen_expr(g, n->c), loop, flow)
                       : loop;
    inner.labels = gen_label(g, n->text, next, inner.repeat, flow.labels);
    int body = gen_statement(g, n->kind == N_FOR ? n->d : n->b, inner.repeat, inner);
    Node *branch = gen_node(g, N_IF, NULL);
    branch->a = n->kind == N_FOR ? n->b : n->a;
    if (!branch->a) {
      branch->a = gen_number(g, 1);
    }
    branch->b = gen_block(g, gen_jump(g, body));
    branch->c = gen_block(g, gen_jump(g, next));
    gen_case(g, loop, branch, flow.handler);
    if (n->kind == N_FOR && n->a) {
      return gen_statement(g, n->a->kind == N_VARIABLES ? n->a : gen_expr(g, n->a),
                           loop, flow);
    }
    return n->kind == N_DO ? body : loop;
  }
  case N_BREAK:
  case N_CONTINUE: {
    GeneratorLabel *label = n->text ? flow.labels : NULL;
    while (label && strcmp(label->name, n->text)) {
      label = label->outer;
    }
    if (n->text) {
      flow.exit = label ? label->exit : 0;
      flow.repeat = label ? label->repeat : 0;
    }
    int target = n->kind == N_BREAK ? flow.exit : flow.repeat;
    if (!target) {
      source_error(n->source, n->start, "invalid generator loop target");
    }
    return target;
  }
  case N_TRY: {
    GeneratorFlow body = flow;
    if (n->d) {
      /* Remember why we entered finally. A yield inside the finalizer may
       * suspend again before the pending completion is delivered. */
      int leave =
          gen_state(g, gen_complete(g, flow, gen_name(g, "#return")), flow.handler);
      int rethrow = gen_state(g, gen_throw(g, "#exception"), flow.handler);
      char *route = source_alloc(n->source->arena, 48);
      snprintf(route, 48, "#finally%d", leave);
      gen_local(g, route, NULL, gen_node(g, N_TYPE_NAME, "number"));
      Node *jump = gen_assign(g, "#pc", gen_name(g, route));
      jump->next = gen_node(g, N_CONTINUE, NULL);
      int finish = gen_statement(g, n->d, gen_state(g, jump, flow.handler), flow);
      int *entries[] = {&next, &body.finish, &body.handler};
      int targets[] = {next, leave, rethrow};
      for (int i = 0; i < 3; i++) {
        Node *set = gen_assign(g, route, gen_number(g, targets[i]));
        set->next = gen_jump(g, finish);
        *entries[i] = gen_state(g, set, flow.handler);
      }
      GeneratorExit way = {.route = route, .finish = finish, .handler = flow.handler};
      Node inside = {.kind = N_BLOCK, .a = n->a, .b = n->c};
      if (flow.exit && gen_leaves(&inside, N_BREAK, NULL)) {
        body.exit = gen_exit(g, &way, flow.exit);
      }
      if (flow.repeat && gen_leaves(&inside, N_CONTINUE, NULL)) {
        body.repeat = gen_exit(g, &way, flow.repeat);
      }
      body.labels = gen_exit_labels(g, &way, &inside, flow.labels);
    }
    if (n->c) {
      int handler = gen_statement(g, n->c, next, body);
      if (n->b) {
        gen_pattern_locals(g, n->b, 0);
        if (n->b->kind == N_NAME) {
          Node *save = gen_assign(g, n->b->text, gen_name(g, "#exception"));
          save->next = gen_jump(g, handler);
          handler = gen_state(g, save, body.handler);
        } else {
          handler = gen_statement(
              g, gen_pattern_assign(g, n->b, gen_name(g, "#exception")), handler, body);
        }
      }
      body.handler = handler;
    }
    return gen_statement(g, n->a, next, body);
  }
  case N_EXPR:
  case N_RETURN: {
    /* A comma or conditional in statement position can suspend in either
     * operand. Keep each continuation in the current exception region. */
    if (n->kind == N_EXPR && n->a->kind == N_BINARY && !strcmp(n->a->text, ",")) {
      next = gen_statement(g, gen_expr(g, n->a->b), next, flow);
      return gen_statement(g, gen_expr(g, n->a->a), next, flow);
    }
    if (n->kind == N_EXPR && n->a->kind == N_CONDITIONAL) {
      Node *branch = gen_node(g, N_IF, NULL);
      branch->a = n->a->a;
      branch->b = gen_expr(g, n->a->b);
      branch->c = gen_expr(g, n->a->c);
      return gen_statement(g, branch, next, flow);
    }
    Node **slot = &n->a;
    if (n->kind == N_EXPR && n->a->kind == N_BINARY && !strcmp(n->a->text, "=") &&
        n->a->a->kind == N_NAME) {
      slot = &n->a->b;
    }
    Node *prefix = gen_operands(g, slot);
    if (prefix) {
      next = gen_statement(g, n, next, flow);
      return gen_sequence(g, prefix, next, flow);
    }
    if (*slot && (*slot)->kind == N_YIELD) {
      int delegate = (*slot)->text != NULL;
      Node *value = gen_context(g, *slot, (*slot)->a, 0, delegate);
      if (n->kind == N_RETURN || slot != &n->a) {
        Node *yielded = *slot;
        *slot = gen_name(g, "#sent");
        if (yielded->flags & F_GENERATOR) {
          (*slot)->flags |= F_GENERATOR;
          (*slot)->start = yielded->start;
        }
        next = gen_statement(g, n, next, flow);
      }
      if (delegate) {
        return gen_delegate(g, value, next, flow);
      }
      int resume = gen_resume(g, next, flow);
      return gen_state(g, gen_record(g, value, resume), flow.handler);
    }
    if (n->kind == N_RETURN) {
      Node *leave = gen_leave(g, flow, gen_context(g, n, n->a, 1, 0));
      /* Only source returns contribute to TReturn. The iterator's external
       * return() and finally dispatch also write the completion slot. */
      leave->a->flags |= F_GENERATOR_RETURN;
      return gen_state(g, leave, flow.handler);
    }
    break;
  }
  default:
    break;
  }
  n->next = gen_jump(g, next);
  return gen_state(g, n, flow.handler);
}

static Node *gen_arrow(Generator *g, Node *body) {
  Node *fn = gen_node(g, N_FUNCTION, NULL);
  fn->flags = F_ARROW;
  fn->a = body;
  return fn;
}

static Node *gen_request(Generator *g, int operation) {
  Node *call = gen_call(g, gen_name(g, "#resume"), gen_number(g, operation));
  call->items->next = gen_name(g, "#input");
  return call;
}

/* NAME stands for a function of the promise module, which gets the list of ITEMS. */
static Node *gen_library(Generator *g, const char *name, Node *items) {
  Node *call = gen_node(g, N_UNARY, name);
  call->a = gen_node(g, N_ARRAY, NULL);
  call->a->items = items;
  return call;
}

static Node *gen_item(Generator *g, const char *list, int index) {
  Node *item = gen_node(g, N_INDEX, NULL);
  item->a = gen_name(g, list);
  item->b = gen_number(g, index);
  return item;
}

/* An async generator serves one request at a time, also when its own body makes more.
 * The promise module keeps them in #requests. The first one starts this task, which
 * goes on until there is none:
 *
 *   async () => {
 *     while (true) {
 *       const #request = take(#requests);
 *       if (!#request) return;
 *       try { answer(#request, #resume(#request[0], #request[1])); }
 *       catch (#error) { refuse(#request, #error); }
 *     }
 *   } */
static Node *gen_server(Generator *g) {
  Generator turn = {.at = g->at};
  turn.body = gen_block(g, NULL);
  gen_local(&turn, "#request",
            gen_library(g, "[[GeneratorTake]]", gen_name(g, "#requests")), NULL);
  Node *stop = gen_node(g, N_IF, NULL);
  stop->a = gen_node(g, N_UNARY, "!");
  stop->a->a = gen_name(g, "#request");
  stop->b = gen_block(g, gen_node(g, N_RETURN, NULL));
  Node *step = gen_call(g, gen_name(g, "#resume"), gen_item(g, "#request", 0));
  step->items->next = gen_item(g, "#request", 1);
  Node *answer = gen_name(g, "#request"), *refuse = gen_name(g, "#request");
  answer->next = step;
  refuse->next = gen_name(g, "#error");
  Node *attempt = gen_node(g, N_TRY, NULL);
  attempt->a = gen_block(g, gen_expr(g, gen_library(g, "[[GeneratorAnswer]]", answer)));
  attempt->b = gen_name(g, "#error");
  attempt->c = gen_block(g, gen_expr(g, gen_library(g, "[[GeneratorRefuse]]", refuse)));
  stop->next = attempt;
  parse_append(&turn.body->items, &turn.locals, stop);
  Node *loop = gen_node(g, N_WHILE, NULL);
  loop->a = gen_node(g, N_BOOL, NULL);
  loop->a->number = 1;
  loop->b = turn.body;
  Node *server = gen_arrow(g, gen_block(g, loop));
  server->flags |= F_ASYNC;
  return server;
}

/* return request([#requests, #serve, OPERATION, #input]) */
static Node *gen_queued(Generator *g, int operation) {
  Node *items = gen_name(g, "#requests");
  Node *serve = items->next = gen_name(g, "#serve");
  Node *kind = serve->next = gen_number(g, operation);
  kind->next = gen_name(g, "#input");
  Node *ret = gen_node(g, N_RETURN, NULL);
  ret->a = gen_library(g, "[[GeneratorRequest]]", items);
  return gen_block(g, ret);
}

static Node *gen_method(Generator *g, const char *name, int operation) {
  Node *property = gen_node(g, N_PROPERTY, name);
  Node *fn = property->a = gen_node(g, N_FUNCTION, NULL);
  fn->flags = F_ARROW;
  fn->items = gen_param(g, "#input", "any");
  fn->items->flags = F_OPTIONAL;
  if (g->ecma_async) {
    fn->a = gen_queued(g, operation);
  } else {
    Node *guard = gen_node(g, N_IF, NULL);
    guard->a = gen_name(g, "#running");
    guard->b = gen_node(g, N_THROW, NULL);
    if (g->python) {
      guard->b->a = gen_call(g, gen_name(g, "$generatorExecuting"), NULL);
    } else {
      guard->b->a = gen_node(g, N_UNARY, "[[GeneratorExecutingError]]");
      guard->b->a->a = gen_number(g, 0);
    }
    Node *running = gen_node(g, N_BOOL, NULL);
    running->number = 1;
    Node *enter = guard->next = gen_assign(g, "#running", running);
    Node *ret = gen_node(g, N_RETURN, NULL);
    ret->a = gen_request(g, operation);
    if (g->python) {
      enter->next = ret;
    } else {
      Node *attempt = enter->next = gen_node(g, N_TRY, NULL);
      attempt->a = gen_block(g, ret);
      attempt->d = gen_block(g, gen_assign(g, "#running", gen_node(g, N_BOOL, NULL)));
    }
    fn->a = gen_block(g, guard);
  }
  return property;
}

static void generator_body(Node *fn) {
  Generator g = {.at = fn, .async = !!(fn->flags & F_ASYNC)};
  const char *extension = strrchr(fn->source->path, '.');
  g.python = extension && !strcmp(extension, ".py");
  g.ecma_async = g.async && !g.python;
  g.body = gen_block(&g, NULL);
  g.dispatch = gen_block(&g, NULL);
  GeneratorFlow root = {0};
  if (!g.python) {
    gen_name_scopes(&g, fn);
  }
  int end = gen_state(&g, gen_record(&g, NULL, 0), 0);
  int first = gen_statement(&g, fn->a, end, root);
  int begin = gen_resume(&g, first, root);
  /* A closed iterator ignores next's argument, echoes a returned value and
   * propagates an injected exception. It never restarts the body. */
  Node *closed = gen_test(&g, 2, gen_throw(&g, "#sent"));
  Node *done = closed->next =
      gen_test(&g, 1, gen_leave(&g, root, gen_name(&g, "#sent")));
  done->next = gen_record(&g, NULL, 0);
  gen_case(&g, 0, closed, 0);
  gen_local(&g, "#pc", gen_number(&g, begin), gen_node(&g, N_TYPE_NAME, "number"));
  gen_local(&g, "#exception", NULL, NULL);
  gen_local(&g, "#return", NULL, NULL);
  Node *step = gen_node(&g, N_FUNCTION, "#resume");
  /* A step already runs in an async task: Python's request or #serve. Any await
   * in the generator can suspend the same stack, just like an await inside a
   * protected block. */
  step->flags = F_ARROW;
  step->items = gen_param(&g, g.python ? "#op" : "#operation", "number");
  step->items->next = gen_param(&g, g.python ? "#input" : "#sent", "any");
  step->annotation = gen_node(&g, N_TYPE_NAME, "any");
  /* A caught exception transfers to the handler active at the suspension
   * point. An uncaught exception closes the iterator permanently. */
  Node *dispatch = gen_node(&g, N_SWITCH, NULL);
  dispatch->flags |= F_GENERATOR;
  dispatch->a = gen_name(&g, "#pc");
  dispatch->b = g.dispatch;
  /* Keep ordinary state transitions inside a single protected call. Only an
   * exception needs to leave the dispatch loop and re-enter at #handler. */
  Node *states = gen_node(&g, N_WHILE, NULL);
  states->a = gen_node(&g, N_BOOL, NULL);
  states->a->number = 1;
  states->b = gen_block(&g, dispatch);
  Node *attempt = gen_node(&g, N_TRY, NULL);
  attempt->a = gen_block(&g, g.python ? NULL : states);
  attempt->b = gen_name(&g, "#caught");
  Node *recover = gen_node(&g, N_IF, NULL);
  recover->a = gen_name(&g, "#handler");
  Node *save = gen_assign(&g, "#exception", gen_name(&g, "#caught"));
  save->next = gen_assign(&g, "#pc", gen_name(&g, "#handler"));
  recover->b = gen_block(&g, save);
  Node *close = gen_assign(&g, "#pc", gen_number(&g, 0));
  if (g.async && !g.ecma_async) {
    /* The private Python iterator has a single consumer. Report uncaught
     * errors to it here, without a second protected call around every step.
     * A yielded exception is still an ordinary value with done=false. */
    Node *failure = gen_node(&g, N_RETURN, NULL);
    close->next = gen_exit_step(&g, failure);
    failure->a = gen_node(&g, N_OBJECT, NULL);
    Node *done = failure->a->items = gen_node(&g, N_PROPERTY, "done");
    done->a = gen_node(&g, N_BOOL, NULL);
    done->a->number = 1;
    Node *error = done->next = gen_node(&g, N_PROPERTY, "error");
    error->a = gen_name(&g, "#caught");
  } else {
    close->next = gen_exit_step(&g, gen_throw(&g, "#caught"));
  }
  recover->c = gen_block(&g, close);
  attempt->c = gen_block(&g, recover);
  Node *loop = gen_node(&g, N_WHILE, NULL);
  loop->a = gen_node(&g, N_BOOL, NULL);
  loop->a->number = 1;
  loop->b = gen_block(&g, attempt);
  Generator frame = {.at = fn};
  frame.body = step->a = gen_block(&g, NULL);
  /* A Python generator has at most one active request. Keep the request
   * and handler next to its program counter, and scratch values inside
   * the protected body. This avoids four new captured cells per step. */
  if (g.python) {
    gen_local(&g, "#operation", NULL, gen_node(&g, N_TYPE_NAME, "number"));
    gen_local(&g, "#sent", NULL, NULL);
    parse_append(&frame.body->items, &frame.locals,
                 gen_assign(&g, "#operation", gen_name(&g, "#op")));
    parse_append(&frame.body->items, &frame.locals,
                 gen_assign(&g, "#sent", gen_name(&g, "#input")));
  }
  Generator body = {.at = fn, .body = attempt->a};
  Generator *scratch = g.python ? &body : &frame;
  gen_local(g.python ? &g : &frame, "#handler", gen_number(&g, 0),
            gen_node(&g, N_TYPE_NAME, "number"));
  gen_local(scratch, "#result", NULL, NULL);
  if (g.delegates) {
    gen_local(scratch, "#method", NULL, NULL);
    if (g.async) {
      gen_local(scratch, "#done", NULL, NULL);
    }
  }
  if (g.python) {
    parse_append(&body.body->items, &body.locals, states);
  }
  parse_append(&frame.body->items, &frame.locals, loop);
  parse_append(&g.body->items, &g.locals, step);
  if (g.ecma_async) {
    gen_local(&g, "#requests", gen_node(&g, N_ARRAY, NULL), NULL);
    gen_local(&g, "#serve", gen_server(&g), NULL);
  } else if (!g.async) {
    gen_local(&g, "#running", gen_node(&g, N_BOOL, NULL),
              gen_node(&g, N_TYPE_NAME, "boolean"));
  }
  Node *ret = gen_node(&g, N_RETURN, NULL);
  ret->a = gen_node(&g, N_OBJECT, NULL);
  if (g.async && !g.ecma_async) {
    Node *resume = ret->a->items = gen_node(&g, N_PROPERTY, "resume");
    resume->a = gen_name(&g, "#resume");
  } else {
    Node *next = ret->a->items = gen_method(&g, "next", 0);
    next->next = gen_method(&g, "return", 1);
    next->next->next = gen_method(&g, "throw", 2);
  }
  parse_append(&g.body->items, &g.locals, ret);
  /* Creation is synchronous even when the resume method is async. */
  if (g.async) {
    g.body->flags |= F_ASYNC;
  }
  fn->flags &= ~F_ASYNC;
  fn->flags |= F_GENERATOR;
  fn->a = g.body;
  if (!fn->annotation) {
    fn->annotation =
        gen_node(&g, N_TYPE_NAME, g.async ? "AsyncGenerator" : "Generator");
    fn->annotation->flags |= F_GENERATOR; /* Inferred, not a source annotation. */
    fn->annotation->items = gen_node(&g, N_TYPE_NAME, "any");
  }
}
