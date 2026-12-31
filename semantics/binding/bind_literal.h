/* Constant script sources can be compiled into the enclosing ZX image. No
 * document or runtime compiler is required by a standalone executable. */
#include "../../core/tree.h"

static int with_block(Node *);

#ifndef ZIRAN_WITHOUT_TYPESCRIPT
#include "../../frontends/typescript/parser.h"

static Source *literal_source(Node *at, const char *text, size_t length) {
  Source *s = source_alloc(at->source->arena, sizeof *s);
  *s = (Source){at->source->path, text, length, at->source->arena, .evaluated = 1};
  return s;
}

/* Await and yield are reserved in their respective formal parameters, but
 * functions inside an initializer supply their own grammar context. */
static void check_literal_parameter(Node *n, unsigned flags) {
  if (!n || n->kind == N_FUNCTION) {
    return;
  }
  if (n->kind == N_NAME && n->text &&
      ((flags & F_ASYNC && !strcmp(n->text, "await")) ||
       (flags & F_GENERATOR && !strcmp(n->text, "yield")))) {
    source_error(n->source, n->start, "TS1212: Invalid parameter identifier.");
  }
  check_literal_parameter(n->a, flags);
  check_literal_parameter(n->b, flags);
  check_literal_parameter(n->c, flags);
  for (Node *item = n->items; item; item = item->next) {
    check_literal_parameter(item, flags);
  }
}

static Node *literal_parameters(Node *call, Node *body, unsigned flags) {
  size_t length = 3;
  for (Node *arg = call->items; arg != body; arg = arg->next) {
    length += arg->text_length + (arg != call->items);
  }
  char *text = source_alloc(call->source->arena, length + 1);
  size_t at = 0;
  text[at++] = '(';
  for (Node *arg = call->items; arg != body; arg = arg->next) {
    if (arg != call->items) {
      text[at++] = ',';
    }
    memcpy(text + at, arg->text, arg->text_length);
    at += arg->text_length;
  }
  /* A trailing line comment must end before the closing delimiter. */
  text[at++] = '\n';
  text[at++] = ')';
  Parser p = {.lex = {.source = literal_source(call, text, at)},
              .script_literal = 1,
              .function_depth = 1};
  lex_next(&p.lex);
  Node *parameters = parse_parameters(&p, 1);
  if (p.lex.token.kind != TOK_END) {
    source_error(call->source, call->start, "TS1005: Invalid Function parameter list.");
  }
  for (Node *arg = parameters; arg; arg = arg->next) {
    check_literal_parameter(arg, flags);
    if (!arg->annotation) {
      arg->annotation = source_node(arg->source, N_TYPE_NAME, arg->start);
      arg->annotation->text = "any";
    }
  }
  return parameters;
}

static Node *completion_node(Node *at, int kind, const char *text) {
  Node *n = source_node(at->source, kind, at->start);
  n->text = text;
  return n;
}

/* The statement that keeps VALUE, or undefined, as the value of the script. */
static Node *keep_completion(Node *at, Node *value) {
  Node *statement = completion_node(at, N_EXPR, NULL);
  Node *assign = statement->a = completion_node(at, N_BINARY, "=");
  assign->a = completion_node(at, N_NAME, "[[Completion]]");
  assign->b = value ? value : completion_node(at, N_UNDEFINED, NULL);
  return statement;
}

static int completes_anew(Node *n) {
  switch (n->kind) {
  case N_IF:
  case N_SWITCH:
  case N_WHILE:
  case N_DO:
  case N_FOR:
  case N_FOR_OF:
  case N_FOR_IN:
  case N_TRY:
    return 1;
  default:
    return 0;
  }
}

/* Lets the expression statements below N keep their values. A statement that can end
 * without one, as an if without else, starts from undefined. Returns whether there is
 * a value, and leaves the script as it is without CHANGE. */
enum { COMPLETE_KEEP = 1, COMPLETE_REPEAT }; /* What runs again starts anew. */

static int keep_completions(Node *n, int change) {
  int found = 0;
  for (Node *previous = NULL; n; previous = n, n = n->next) {
    int with = n->kind == N_BLOCK && with_block(n), part = change;
    switch (n->kind) {
    case N_EXPR:
      if (n->a->kind == N_BINARY && (n->a->flags & (F_FOR_IN_WRITE | F_FOR_OF_WRITE))) {
        break; /* The head of a loop. */
      }
      if (change) {
        n->a = keep_completion(n, n->a)->a;
      }
      found = 1;
      break;
    case N_WHILE:
    case N_DO:
    case N_FOR:
    case N_FOR_OF:
    case N_FOR_IN:
      part = change ? COMPLETE_REPEAT : 0;
      /* fall through */
    case N_IF:
    case N_SWITCH:
    case N_TRY:
      /* What runs in finally does not count. */
      found |= keep_completions(n->b, part) | keep_completions(n->c, part);
      found |= keep_completions(n->kind == N_TRY ? n->a : n->d, part);
      break;
    case N_BLOCK:
      found |= with ? 0 : keep_completions(n->a, change);
      found |= keep_completions(n->items, change);
      break;
    default:
      break;
    }
    if (!change || (n->kind == N_BLOCK ? !with : !completes_anew(n))) {
      continue;
    }
    if (previous) {
      Node *reset = keep_completion(n, NULL);
      reset->next = n;
      previous->next = reset;
    } else if (change == COMPLETE_REPEAT) {
      Node *inner = source_alloc(n->source->arena, sizeof *inner);
      *inner = *n;
      inner->next = NULL;
      *n = (Node){.kind = N_BLOCK,
                  .source = n->source,
                  .start = n->start,
                  .next = n->next,
                  .items = keep_completion(n, NULL)};
      n->items->next = inner;
    }
  }
  return found;
}

/* Parse the entire script before binding it. A syntax error prevents even
 * statements earlier in the string from running. All partial nodes are owned
 * by the source arena and can be discarded together. */
/* Sloppy functions with plain parameters can give a name to several of them, and the
 * last one has it. Everywhere else that is an error of syntax. */
static void repeated_parameters(Node *n, int strict, int root, int depth) {
  for (; n && depth < 512; n = n->next) {
    int sloppy = !strict;
    if (n->kind == N_FUNCTION) {
      sloppy = sloppy && !(n->flags & (F_STRICT_BODY | F_CLASS));
      const char *text = n->source->text + n->start;
      int plain = sloppy && !(n->flags & F_ARROW) &&
                  (root || !strncmp(text, "function", 8) || !strncmp(text, "async", 5));
      for (Node *p = n->items; p; p = p->next) {
        plain = plain && p->a->kind == N_NAME && !p->b && !(p->flags & F_REST);
      }
      size_t place = 0;
      for (Node *p = n->items; p; p = p->next, place++) {
        Node *later = p->a->kind == N_NAME ? p->next : NULL;
        while (later &&
               (later->a->kind != N_NAME || strcmp(later->a->text, p->a->text))) {
          later = later->next;
        }
        if (!later) {
          continue;
        }
        if (!plain) {
          source_syntax_diagnostic(n->source, later->start,
                                   "TS2300: duplicate binding %s", p->a->text);
        }
        char *hidden = source_alloc(n->source->arena, 32);
        snprintf(hidden, 32, "[[parameter %zu]]", place);
        p->a->text = hidden;
      }
    }
    Node *const parts[] = {n->a, n->b, n->c, n->d, n->items};
    for (int i = 0; i < 5; i++) {
      repeated_parameters(parts[i], !sloppy, 0, depth + 1);
    }
    if (root) {
      return;
    }
  }
}

static Node *literal_script(Node *call, Node *body, unsigned flags) {
  Source *s =
      literal_source(call, body ? body->text : "", body ? body->text_length : 0);
  Arena *arena = s->arena;
  jmp_buf syntax;
  jmp_buf *outer = arena->script_syntax;
  if (setjmp(syntax)) {
    arena->script_syntax = outer;
    return NULL;
  }
  arena->script_syntax = &syntax;
  if (flags) {
    Node *parameters = literal_parameters(call, body, flags);
    Node *fn = parse_function_literal(s, parameters, flags);
    repeated_parameters(fn, 0, 1, 0);
    arena->script_syntax = outer;
    return fn;
  }
  Node *fn = body ? body->b : NULL;
  if (!fn) {
    Parser p = {.lex = {.source = s}, .strict = !!(call->flags & F_STRICT_EVAL)};
    fn = parse_script_literal(&p);
  } else if (fn->source->literal == 2) {
    arena->script_syntax = outer;
    return NULL;
  }
  repeated_parameters(fn->a->items, !!(fn->flags & F_STRICT_BODY), 0, 0);
  arena->script_syntax = outer;
  Node *tail = fn->a->items;
  while (tail && tail->next) {
    tail = tail->next;
  }
  /* Direct eval sees local bindings. Its value is that of the last expression
   * statement which ran. */
  if (tail && tail->kind == N_EXPR) {
    tail->kind = N_RETURN;
  } else if (keep_completions(fn->a->items, 0)) {
    keep_completions(fn->a->items, 1);
    Node *binding = completion_node(fn, N_VARIABLES, NULL);
    binding->items = completion_node(fn, N_BIND, NULL);
    binding->items->a = completion_node(fn, N_NAME, "[[Completion]]");
    binding->items->annotation = completion_node(fn, N_TYPE_NAME, "any");
    binding->next = fn->a->items;
    fn->a->items = binding;
    tail->next = completion_node(fn, N_RETURN, NULL);
    tail->next->a = completion_node(fn, N_NAME, "[[Completion]]");
  }
  return fn;
}

#else
static Node *literal_script(Node *call, Node *body, unsigned flags) {
  (void)body, (void)flags;
  zx_error("%s: this compiler has no TypeScript support", call->source->path);
}
#endif

/* The text of a constant that is not a string itself, or NULL. */
static const char *constant_text(Scope *scope, Node *n) {
  if (n->kind == N_NUMBER && n->number >= 0 && n->number < 1e9 &&
      n->number == (int)n->number) {
    char *text = source_alloc(n->source->arena, 12);
    snprintf(text, 12, "%d", (int)n->number);
    return text;
  }
  if (n->kind == N_NAME && !strcmp(n->text, "undefined")) {
    Symbol *known = frontend_find(scope, n->text, 0);
    return !known || known->builtin ? n->text : NULL;
  }
  if (n->kind == N_UNARY && !strcmp(n->text, "void")) {
    return n->a->kind == N_NUMBER ? "undefined" : NULL;
  }
  return n->kind == N_NULL        ? "null"
         : n->kind == N_UNDEFINED ? "undefined"
         : n->kind == N_BOOL      ? (n->number ? "true" : "false")
                                  : NULL;
}

/* Emit an immediate throw at the original call site. Bind the error against
 * the intrinsic scope even if the program shadows the name SyntaxError. */
static void literal_syntax_error(Frontend *f, SourceModule *m, Node *call) {
  Source *s = call->source;
  size_t at = call->start;
  call->flags &= ~F_CONSTRUCT;
  call->items = NULL;
  Node *fn = call->a = source_node(s, N_FUNCTION, at);
  fn->flags = F_ARROW;
  fn->a = source_node(s, N_BLOCK, at);
  Node *fail = fn->a->items = source_node(s, N_THROW, at);
  fail->a = source_node(s, N_CALL, at);
  fail->a->a = source_node(s, N_NAME, at);
  fail->a->a->text = "SyntaxError";
  Node *message = fail->a->items = source_node(s, N_STRING, at);
  message->text = "Invalid script syntax";
  message->text_length = strlen(message->text);
  bind_node(f, m, f->builtins, fn);
}

static int eval_default_conflict(Node *function, Node *script);

/* EvalDeclarationInstantiation checks the entire set of hoisted declarations
 * before running any statement. Stop at the caller's variable environment.
 * A simple catch parameter is exempt, but an enclosing let still conflicts. */
static int eval_declaration_conflict(Scope *caller, Scope *script) {
  for (Symbol *var = script->symbols; var; var = var->next) {
    Node *decl = var->declaration;
    if (var->is_type || !decl ||
        (decl->kind != N_FUNCTION &&
         !(decl->kind == N_BIND && (decl->flags & F_VAR)))) {
      continue;
    }
    Symbol *visible = frontend_find(caller, var->name, 0);
    for (Scope *at = caller; at && visible; at = at->parent) {
      int function = at->owner && at->owner->kind == N_FUNCTION;
      if (visible->scope == at) {
        Node *other = visible->declaration;
        if (other && ((other->kind == N_BIND && !(other->flags & F_VAR)) ||
                      (other->kind == N_FUNCTION && !function) ||
                      (other->kind == N_TRY && other->b && other->b->kind != N_NAME))) {
          return 1;
        }
        if (!other || other->kind != N_TRY) {
          break;
        }
        visible = frontend_find(at->parent, var->name, 0);
      }
      if (function) {
        break;
      }
    }
  }
  return 0;
}

/* Whether N is made of literals alone. */
static int literal_text(const Node *n) {
  return n->kind == N_STRING || n->kind == N_NUMBER ||
         (n->kind == N_BINARY && !strcmp(n->text, "+") && literal_text(n->a) &&
          literal_text(n->b));
}

/* Whether CALL has a text for eval. It ignores what follows, which must do nothing. */
static int one_text(const Node *call) {
  const Node *arg = call->items;
  while (arg && arg->next && literal_text(arg->next)) {
    arg = arg->next;
  }
  return arg && !arg->next;
}

static int bind_literal_call(Frontend *f, SourceModule *m, Scope *scope, Node *call,
                             int isolated) {
  if (call->a->kind != N_NAME || (m->tree->flags & F_WEB_SCRIPT)) {
    return 0;
  }
  const char *name = call->a->text;
  int evaluate = !strcmp(name, "eval");
  if (!evaluate && strcmp(name, "Function")) {
    return 0;
  }
  Symbol *target = frontend_find(scope, name, 0);
  if (!target || target->builtin != (evaluate ? FRONTEND_WINDOW_MEMBER
                                              : FRONTEND_WINDOW_CONSTRUCTOR)) {
    return 0;
  }
  if (evaluate && ((call->flags & F_CONSTRUCT) || !one_text(call))) {
    return 0;
  }
  if (evaluate) {
    call->items->next = NULL;
  }
  Node *body = NULL;
  for (Node *arg = call->items; arg; arg = arg->next) {
    if (arg->kind != N_STRING && (evaluate || !constant_text(scope, arg))) {
      return 0;
    }
  }
  for (Node *arg = call->items; arg; arg = arg->next) {
    if (arg->kind != N_STRING) {
      const char *text = constant_text(scope, arg);
      arg->kind = N_STRING;
      arg->text = text;
      arg->text_length = strlen(text);
      arg->a = NULL;
    }
    body = arg;
  }
  /* A sloppy direct eval was parsed to declare its variables in its caller. */
  Node *fn = evaluate && body->c
                 ? body->c
                 : literal_script(call, body, evaluate ? 0 : F_CONSTRUCT);
  if (!fn) {
    literal_syntax_error(f, m, call);
    return 1;
  }
  if (evaluate) {
    Source *s = fn->source;
    if (isolated) {
      /* The realm supplies its own global object. The compiler must not
       * capture the lexical environment of the caller of evaluate(). */
      Node *global = fn->items = source_node(s, N_PARAM, 0);
      global->a = source_node(s, N_NAME, 0);
      global->a->text = "globalThis";
      global->annotation = source_node(s, N_TYPE_NAME, 0);
      global->annotation->text = "any";
    }
    fn->flags |= F_ARROW;
    if (scope == f->defaults && !(fn->flags & F_STRICT_BODY) &&
        eval_default_conflict(scope->owner, fn->a)) {
      literal_syntax_error(f, m, call);
      return 1;
    }
    call->items = NULL;
    call->a = fn;
    bind_node(f, m, scope, fn);
    if (!isolated && scope != m->scope->parent && !(fn->flags & F_STRICT_BODY) &&
        eval_declaration_conflict(scope, fn->scope)) {
      literal_syntax_error(f, m, call);
    }
  } else {
    /* Function creates a global function, never a closure over the caller. */
    /* The body keeps its script source. Diagnostics about the function value
     * belong to the expression which constructed it in the enclosing file. */
    fn->source = call->source;
    fn->start = call->start;
    fn->end = call->end;
    fn->next = call->next;
    *call = *fn;
    bind_node(f, m, f->builtins, call);
  }
  return 1;
}
