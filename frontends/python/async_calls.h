/* asyncio.run() and await in the generated code.
 *
 * Every target runs one event loop, so asyncio.run(x) cannot block: it becomes
 * an await. The code around it must then be async itself. That holds for the
 * entry module and for async functions; a plain module function that calls
 * asyncio.run() becomes async too, and so does every function that calls it by
 * name. All its calls are awaited, so callers see results and exceptions as
 * before. Anywhere a caller could receive the promise instead, compilation stops. */

enum { ASYNC_MODULE = 1, ASYNC_RUN, ASYNC_FUNCTION };

typedef struct AsyncName {
  const char *name;
  int kind;
  Tree *definition;
  struct AsyncName *next;
} AsyncName;

static AsyncName *async_name(AsyncName *names, const char *name, int kind) {
  for (; names; names = names->next) {
    if (names->kind == kind && !strcmp(names->name, name)) {
      return names;
    }
  }
  return NULL;
}

static void add_async_name(Python *p, const char *name, int kind, Tree *definition) {
  AsyncName *added = source_alloc(p->arena, sizeof *added);
  *added = (AsyncName){name, kind, definition, p->async_names};
  p->async_names = added;
}

/* A call that runs a coroutine to its end before it returns. */
static int run_call(Python *p, Tree *n) {
  Tree *fn = field(n, "func");
  if (!is(n, "Call")) {
    return 0;
  }
  if (is(fn, "Attribute")) {
    return !strcmp(text(fn, "attr"), "run") && is(field(fn, "value"), "Name") &&
           async_name(p->async_names, text(field(fn, "value"), "id"), ASYNC_MODULE);
  }
  return is(fn, "Name") && async_name(p->async_names, text(fn, "id"), ASYNC_RUN);
}

static int async_function_call(Python *p, Tree *n) {
  Tree *fn = field(n, "func");
  return is(n, "Call") && is(fn, "Name") &&
         async_name(p->async_names, text(fn, "id"), ASYNC_FUNCTION);
}

static int part_of(Tree *n, const char *name) {
  return !strcmp(n->field, name);
}

/* Decorators, defaults and base classes run where the definition stands. */
static int runs_outside(Tree *n) {
  return part_of(n, "decorator_list") || part_of(n, "defaults") ||
         part_of(n, "kw_defaults") || part_of(n, "bases") || part_of(n, "keywords") ||
         part_of(n, "returns") || part_of(n, "annotation");
}

/* Whether evaluating this node, outside nested functions, can wait. */
static int suspends(Python *p, Tree *n) {
  if (!n) {
    return 0;
  }
  if (is(n, "Await") || run_call(p, n) || async_function_call(p, n)) {
    return 1;
  }
  int nested = function(n) || is(n, "ClassDef");
  if (is(n, "GeneratorExp")) {
    return suspends(p, field(field(n, "generators"), "iter"));
  }
  for (Tree *part = n->child; part; part = part->next) {
    if (nested && is(n, "ClassDef") && !runs_outside(part)) {
      continue;
    }
    if (nested && !is(n, "ClassDef") && part_of(part, "args")) {
      for (Tree *arg = part->child; arg; arg = arg->next) {
        if (runs_outside(arg) && suspends(p, arg)) {
          return 1;
        }
      }
    } else if ((!nested || runs_outside(part)) && suspends(p, part)) {
      return 1;
    }
  }
  return 0;
}

static int body_suspends(Python *p, Tree *body) {
  for (; body; body = more(body)) {
    if (suspends(p, body)) {
      return 1;
    }
  }
  return 0;
}

static void find_asyncio(Python *p, Tree *n) {
  for (; n; n = n->next) {
    /* Task construction needs the context snapshot hook even when only
     * the basic asyncio calls are used. */
    if (is(n, "Attribute") && !strcmp(text(n, "attr"), "get_context")) {
      p->asyncio_sync = 1;
    }
    int from = is(n, "ImportFrom");
    if (is(n, "Import") || from) {
      for (Tree *a = field(n, "names"); a; a = more(a)) {
        const char *module = from ? text(n, "module") : text(a, "name");
        if (!strcmp(module, "contextvars") || !strcmp(module, "_contextvars")) {
          p->asyncio_sync = 1;
        }
        if (strcmp(module, "asyncio")) {
          continue;
        }
        const char *name = field(a, "asname") ? text(a, "asname") : text(a, "name");
        if (!from) {
          add_async_name(p, name, ASYNC_MODULE, NULL);
        } else if (!strcmp(text(a, "name"), "run")) {
          add_async_name(p, name, ASYNC_RUN, NULL);
        }
        p->async_entry = 1;
      }
    }
    find_asyncio(p, n->child);
  }
}

static int has_async_function(Python *p) {
  AsyncName *name = p->async_names;
  while (name && name->kind != ASYNC_FUNCTION) {
    name = name->next;
  }
  return name != NULL;
}

static _Noreturn void run_place(Python *p, Tree *n) {
  source_error(p->source, n->offset,
               "Python: asyncio.run works in the main module and in its undecorated "
               "functions that are only called by name");
}

/* Explicit loops also need selectors, descriptor handling and loop policies.
 * Keep ordinary coroutine programs independent of those dependencies. */
static const char *const loop_exports[] = {"BaseEventLoop",
                                           "Server",
                                           "SelectorEventLoop",
                                           "EventLoop",
                                           "DefaultEventLoopPolicy",
                                           "get_event_loop_policy",
                                           "set_event_loop_policy",
                                           "new_event_loop",
                                           "get_event_loop",
                                           "set_event_loop",
                                           NULL};

static void asyncio_member(Python *p, Tree *n, const char *name) {
  for (size_t i = 0; loop_exports[i]; i++) {
    if (!strcmp(name, loop_exports[i])) {
      p->asyncio_events = p->asyncio_sync = 1;
      return;
    }
  }
  if (listed(" iscoroutinefunction coroutines ", name)) {
    p->asyncio_predicates = 1;
    return;
  }
  /* The first seven are in asyncio.c, the others in asyncio_sync.py. */
  static const char *const known[] = {"run",
                                      "sleep",
                                      "gather",
                                      "create_task",
                                      "CancelledError",
                                      "InvalidStateError",
                                      "TimeoutError",
                                      "wait_for",
                                      "timeout",
                                      "Timeout",
                                      "Lock",
                                      "Event",
                                      "Queue",
                                      "QueueEmpty",
                                      "QueueFull",
                                      "TaskGroup",
                                      "QueueShutDown",
                                      "LifoQueue",
                                      "PriorityQueue",
                                      "Future",
                                      "all_tasks",
                                      "current_task",
                                      "get_running_loop",
                                      "ensure_future",
                                      "isfuture",
                                      "iscoroutine",
                                      "Semaphore",
                                      "BoundedSemaphore",
                                      "Condition",
                                      "BrokenBarrierError",
                                      "Barrier",
                                      "IncompleteReadError",
                                      "LimitOverrunError",
                                      "SendfileNotAvailableError",
                                      "StreamReader",
                                      "BaseTransport",
                                      "ReadTransport",
                                      "WriteTransport",
                                      "Transport",
                                      "DatagramTransport",
                                      "SubprocessTransport",
                                      "AbstractServer",
                                      "AbstractChildWatcher",
                                      "AbstractEventLoopPolicy",
                                      "AbstractEventLoop",
                                      "Handle",
                                      "TimerHandle",
                                      "timeout_at",
                                      "BaseProtocol",
                                      "Protocol",
                                      "BufferedProtocol",
                                      "DatagramProtocol",
                                      "SubprocessProtocol",
                                      "StreamReaderProtocol",
                                      "StreamWriter",
                                      "wait",
                                      "shield",
                                      "as_completed",
                                      "FIRST_COMPLETED",
                                      "FIRST_EXCEPTION",
                                      "ALL_COMPLETED"};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
    if (!strcmp(known[i], name)) {
      p->asyncio_sync |= i >= 7;
      return;
    }
  }
  source_error(p->source, n->offset, "Python: asyncio.%s is not supported", name);
}

/* Whether the code at this place may wait for a coroutine. */
enum { IN_PLAIN, IN_ASYNC };

static void check_async(Python *p, Tree *n, int place, int entry);

static void check_function(Python *p, Tree *n, int place, int entry) {
  int inner = is(n, "AsyncFunctionDef") ? IN_ASYNC : IN_PLAIN;
  AsyncName *runner = async_name(p->async_names, text(n, "name"), ASYNC_FUNCTION);
  if (runner) {
    if (runner->definition != n || field(n, "decorator_list")) {
      run_place(p, n);
    }
    inner = IN_ASYNC;
  }
  for (Tree *part = n->child; part; part = part->next) {
    if (part_of(part, "args")) {
      for (Tree *arg = part->child; arg; arg = arg->next) {
        check_async(p, arg, place, entry);
      }
    } else {
      check_async(p, part, runs_outside(part) ? place : inner, entry);
    }
  }
}

/* Names that would hide or replace a function that became async. */
static void check_binding(Python *p, Tree *n) {
  static const char *const names[] = {"name", "asname", "arg", "rest"};
  if (is(n, "keyword")) {
    return;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (async_name(p->async_names, text(n, names[i]), ASYNC_FUNCTION)) {
      run_place(p, n);
    }
  }
  if (is(n, "Global") || is(n, "Nonlocal")) {
    for (Tree *name = field(n, "names"); name; name = more(name)) {
      if (async_name(p->async_names, name->text, ASYNC_FUNCTION)) {
        run_place(p, n);
      }
    }
  }
}

static void check_async(Python *p, Tree *n, int place, int entry) {
  if (function(n)) {
    check_function(p, n, place, entry);
    return;
  }
  check_binding(p, n);
  if (is(n, "ImportFrom") && !strcmp(text(n, "module"), "asyncio")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      asyncio_member(p, n, text(a, "name"));
    }
  }
  int run = run_call(p, n), called = run || async_function_call(p, n);
  Tree *fn = field(n, "func");
  if (is(n, "Call") && is(fn, "Name") && !strcmp(text(fn, "id"), "globals") &&
      has_async_function(p)) {
    source_error(p->source, n->offset,
                 "Python: globals() cannot hand out functions that call asyncio.run");
  }
  if (called && (place == IN_PLAIN || !entry)) {
    run_place(p, n);
  }
  if (is(n, "Name") && (async_name(p->async_names, text(n, "id"), ASYNC_FUNCTION) ||
                        async_name(p->async_names, text(n, "id"), ASYNC_RUN))) {
    run_place(p, n);
  }
  if (is(n, "Attribute") && is(field(n, "value"), "Name") &&
      async_name(p->async_names, text(field(n, "value"), "id"), ASYNC_MODULE)) {
    asyncio_member(p, n, text(n, "attr"));
    if (!strcmp(text(n, "attr"), "run")) {
      run_place(p, n);
    }
  }
  Tree *source = is(n, "GeneratorExp") ? field(n, "generators") : NULL;
  for (Tree *part = n->child; part; part = part->next) {
    if (called && part_of(part, "func")) {
      continue;
    }
    int inside = is(n, "ClassDef") && !runs_outside(part) ? IN_PLAIN : place;
    if (part == source) {
      for (Tree *item = part->child; item; item = item->next) {
        check_async(p, item, part_of(item, "iter") ? place : IN_PLAIN, entry);
      }
    } else {
      check_async(p, part, source ? IN_PLAIN : inside, entry);
    }
  }
}

static void async_functions(Python *p, Tree *body, int entry) {
  find_asyncio(p, body);
  for (int found = entry && p->async_names; found;) {
    found = 0;
    for (Tree *n = body; n; n = more(n)) {
      if (is(n, "FunctionDef") && !yields(field(n, "body")) &&
          !async_name(p->async_names, text(n, "name"), ASYNC_FUNCTION) &&
          body_suspends(p, field(n, "body"))) {
        add_async_name(p, text(n, "name"), ASYNC_FUNCTION, n);
        found = 1;
      }
    }
  }
  for (Tree *n = body; n; n = more(n)) {
    check_async(p, n, IN_ASYNC, entry);
  }
}
