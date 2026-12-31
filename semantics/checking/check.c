#include "check.h"
#include "../../core/tree.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "held_types.h"

void check_binding(Check *, Node *);
void check_iteration(Check *, Node *);

/* Whether a variable with this initializer still waits for its first value. */
int check_no_value(const Node *initial) {
  return !initial || initial->kind == N_NULL || initial->kind == N_UNDEFINED;
}

int check_tracks_assignment(const Node *decl) {
  return decl && !(decl->flags & (F_AMBIENT | F_DEFINITE)) &&
         ((decl->flags & F_VAR) ||
          (decl->kind == N_BIND && !decl->b && decl->annotation));
}

/* Assignment flow may turn an uninitialized read into an error type. A
 * switch can still compare the declared types and report a disjoint case. */
static Type *switch_type(Check *c, Node *n, Type *context) {
  Type *type = check_expression(c, n, context);
  if (type->kind == TYPE_ANY && n->kind == N_NAME && n->symbol &&
      n->symbol->declaration && n->symbol->declaration->annotation &&
      check_tracks_assignment(n->symbol->declaration)) {
    return frontend_symbol_type(c->frontend, n->symbol);
  }
  return type;
}

/* An expression such as x ?? fallback has no stable storage location to
 * narrow. Its evaluated type can still be a finite union of literals. */
static int covered_literals(Type *type, Node *cases) {
  if (type->kind == TYPE_UNION) {
    return covered_literals(type->element, cases) &&
           covered_literals(type->result, cases);
  }
  if (type->kind != TYPE_LITERAL) {
    return 0;
  }
  for (Node *item = cases; item; item = item->next) {
    Type *label = item->kind == N_CASE && item->a ? item->a->type : NULL;
    if (label && label->kind == TYPE_LITERAL && check_assignable(type, label, 0)) {
      return 1;
    }
  }
  return 0;
}

/* A case can match if any pair of union constituents is comparable. */
/* Whether the cases of a switch over SUBJECT left nothing for a default. */
static int exhausted(Check *remaining, Node *subject) {
  if (subject->kind == N_UNARY) {
    subject = subject->a;
  }
  for (; subject; subject = subject->a) {
    Type *rest = check_known(remaining, subject);
    if (rest && rest->kind == TYPE_NEVER) {
      return 1;
    }
    if (subject->kind != N_GET && subject->kind != N_INDEX) {
      return 0;
    }
  }
  return 0;
}

static int case_overlaps(Type *subject, Type *test) {
  /* Null and undefined are valid case labels even for a non-nullable
   * discriminant. The reverse comparison still requires overlap. */
  if (test->kind == ZX_NULL ||
      (test->kind == ZX_VOID && test->name && !strcmp(test->name, "undefined"))) {
    return 1;
  }
  if (subject->syntax && subject->syntax->kind == N_TYPE_PARAMETER &&
      subject->element) {
    return case_overlaps(subject->element, test);
  }
  if (test->syntax && test->syntax->kind == N_TYPE_PARAMETER && test->element) {
    return case_overlaps(subject, test->element);
  }
  if (subject->kind == TYPE_UNION) {
    return case_overlaps(subject->element, test) ||
           case_overlaps(subject->result, test);
  }
  if (test->kind == TYPE_UNION) {
    return case_overlaps(subject, test->element) ||
           case_overlaps(subject, test->result);
  }
  return check_assignable(subject, test, 0) || check_assignable(test, subject, 0);
}

static int inferred_local(Node *decl) {
  return decl && decl->kind == N_BIND && check_no_value(decl->b) && !decl->annotation &&
         !(decl->flags & (F_VAR | F_CONST | F_AMBIENT)) && decl->a &&
         decl->a->kind == N_NAME && decl->a->symbol && decl->a->symbol->type &&
         decl->a->symbol->type->kind == TYPE_UNKNOWN;
}

// A binding already joined here wins over older writes, including a
// write in finally. A narrowing before entry can be superseded by both arms.
static int already_joined(Check *c, Narrow *base, Node *name) {
  for (Narrow *v = c->flow; v && v != base; v = v->next) {
    if (v->expression->kind == N_NAME &&
        frontend_resolve(v->expression->symbol) == frontend_resolve(name->symbol)) {
      return 1;
    }
  }
  return 0;
}

// Keep new assignments only when they hold on every continuing path.
// Walk newest first so each binding gets its final type at the join.
void check_join_assignments(Check *c, Narrow *base, Check *first, Narrow *entry,
                            Check *other) {
  for (Narrow *v = first->flow; v && v != entry; v = v->next) {
    Node *name = v->expression;
    if (name->kind != N_NAME || !name->symbol || already_joined(c, base, name)) {
      continue;
    }
    Node *decl = name->symbol->declaration;
    if (!check_tracks_assignment(decl) && !inferred_local(decl) &&
        (!other || !decl || (decl->kind != N_BIND && decl->kind != N_PARAM))) {
      continue;
    }
    if (!other) {
      check_remember(c, name, v->type);
      check_joined(c, first, first);
      c->flow->assigned = v->assigned;
      c->flow->written = v->written;
    } else {
      Type *alternate = check_known(other, name);
      if (alternate) {
        Type *joined = check_flow_union(c->frontend, v->type, alternate);
        Type *declared = name->symbol->type;
        if (declared && declared->kind == TYPE_UNKNOWN && !declared->syntax &&
            joined->kind == TYPE_UNION && check_assignable(declared, joined, 0)) {
          joined = declared;
        }
        check_remember(c, name, joined);
        check_joined(c, first, other);
        c->flow->assigned = v->assigned && check_assigned(other, name);
        c->flow->written = v->written;
      }
    }
  }
}

/* Merge paths reaching the same loop break or immediate function return.
 * A throw does not reach either continuation. */
void check_record_exit(Check *c, BreakTarget *target) {
  if (target->collect && target->reached) {
    Check joined = *c, previous = *c;
    joined.flow = target->entry;
    previous.flow = target->flow;
    check_join_flow(&joined, &previous, c);
    target->flow = joined.flow;
  } else {
    target->flow = c->flow;
  }
  target->reached = 1;
}

/* A path may not execute at all. Merge the element types established by
 * writes on that path with the incoming array, leaving ordinary
 * definite-assignment facts unchanged. */
static void join_array_writes(Check *c, Check *body, Narrow *base) {
  for (Narrow *v = body->flow; v && v != base; v = v->next) {
    Node *name = v->expression;
    if (name->kind != N_NAME || v->type->kind != ZX_ARRAY || !v->type->syntax ||
        v->type->syntax->kind != N_ARRAY || already_joined(c, base, name)) {
      continue;
    }
    Type *before = check_known(c, name);
    if (before && before->syntax == v->type->syntax) {
      check_assign(c, name, check_union(c->frontend, before, v->type));
    }
  }
}

// A finally block can observe a local before initialization or after any
// completed assignment in try or catch. Keep this flow local to finally.
static void finally_locals(Check *finish, Narrow *base, Check *branch) {
  for (Narrow *v = branch->flow; v && v != base; v = v->next) {
    Node *name = v->expression;
    if (name->kind != N_NAME || !name->symbol) {
      continue;
    }
    Node *decl = name->symbol->declaration;
    if (inferred_local(decl)) {
      Type *prior = check_known(finish, name);
      if (prior && prior != v->type) {
        check_remember(finish, name, check_union(finish->frontend, prior, v->type));
        check_joined(finish, branch, finish);
      }
    }
  }
}

/* The lowered body returns a record of resume methods. The iterator method
 * is implicit and returns that same record. When a declaration specifies both
 * protocols, its next() must also satisfy the iterator produced by the method. */
static void check_generator_return(Frontend *f, Node *fn, Type *value, Type *expected) {
  Node *at = fn->annotation;
  if (expected->kind == ZX_VOID && !expected->name) {
    source_diagnostic(at->source, at->start,
                      "TS2505: A generator cannot have a 'void' type annotation.");
    return;
  }
  if (value->kind == ZX_OBJECT) {
    int async = !!(fn->a->flags & F_ASYNC);
    value->disposal[async] = frontend_disposal_method(f, async);
  }
  const char *key =
      (fn->a->flags & F_ASYNC) ? "[Symbol.asyncIterator]" : "[Symbol.iterator]";
  Type *method = check_property(f, expected, key);
  if (method && method->kind == ZX_FUNCTION && value->kind == ZX_OBJECT) {
    Type *next = check_property(f, expected, "next");
    Type *iter_next = check_property(f, method->result, "next");
    if (next && iter_next && !check_assignable(iter_next, next, 0)) {
      source_diagnostic(
          at->source, at->start,
          "TS2322: Generator and iterable have incompatible next methods.");
      return;
    }
    Symbol *self = source_alloc(&f->arena, sizeof *self);
    self->name = key;
    self->type = frontend_primitive(f, ZX_FUNCTION);
    self->type->result = value;
    self->next = value->properties;
    value->properties = self;
  }
  require_type(at, value, expected);
}

#include "loop_types.h"

/* A copy of C for a branch or loop body. What that returns is joined afterwards, so it
 * starts without the results so far, which would be joined with themselves each time.
 */
static Check part_of(const Check *c) {
  Check part = *c;
  part.result = NULL;
  return part;
}

/* One round over the loop N. */
static int check_loop(Check *c, Node *n, CheckLabel *label, LoopVariable *variables) {
  int terminal = 0;
  check_turn(c, n);
  switch (n->kind) {
  case N_DO: {
    loop_heads(c, variables);
    Check body = part_of(c);
    Narrow *entry = c->flow;
    BreakTarget exits = {.collect = 1, .entry = entry}, repeats = exits;
    body.in_loop++;
    body.loop_breaks = variables; /* What repeats still sees the condition. */
    body.loop_repeats = NULL;
    body.break_target = &exits;
    body.continue_target = &repeats;
    if (label) {
      label->breaks = &exits;
      label->repeats = &repeats;
    }
    int ended = check_statement(&body, n->b);
    /* The condition follows the end of the body and every continue. */
    if (repeats.reached) {
      if (!ended) {
        check_record_exit(&body, &repeats);
      }
      body.flow = repeats.flow;
      ended = 0;
    }
    check_statement_condition(&body, n, n->a);
    Check done = body, breaks = *c, again = body;
    check_narrow(&done, n->a, 0);
    if (!ended && variables) {
      check_narrow(&again, n->a, 1);
      loop_edge(&again, variables, 0);
      if (!(n->a->kind == N_BOOL && n->a->number)) {
        loop_edge(&done, variables, 1);
      }
    }
    breaks.flow = exits.flow;
    /* The body runs at least once, so its assignments hold after the loop. */
    if (!ended && !(n->a->kind == N_BOOL && n->a->number)) {
      check_join_assignments(c, entry, &done, entry, exits.reached ? &breaks : &done);
    } else {
      terminal = !exits.reached;
      if (exits.reached) {
        check_join_assignments(c, entry, &breaks, entry, &breaks);
      }
    }
    join_array_writes(c, &body, entry);
    c->result = check_union(c->frontend, c->result, body.result);
    break;
  }
  case N_FOR_OF:
  case N_FOR_IN: {
    loop_heads(c, variables);
    loop_edge(c, variables, 1);
    Check body = part_of(c);
    body.in_loop++;
    body.loop_breaks = body.loop_repeats = variables;
    body.break_target = body.continue_target = NULL;
    check_iteration(&body, n);
    if (!check_statement(&body, n->d)) {
      loop_edge(&body, variables, 0);
    }
    join_array_writes(c, &body, c->flow);
    c->result = check_union(c->frontend, c->result, body.result);
    break;
  }
  case N_WHILE:
  case N_FOR: {
    Check body = part_of(c);
    BreakTarget exits = {0};
    body.in_loop++;
    body.loop_breaks = body.loop_repeats = variables;
    body.break_target = &exits;
    body.continue_target = NULL;
    if (label) {
      label->breaks = &exits;
    }
    if (n->kind == N_FOR && n->a) {
      if (n->a->kind == N_VARIABLES) {
        check_statement(&body, n->a);
      } else {
        check_expression(&body, n->a, NULL);
      }
      /* The initializer executes even when the loop body never runs. */
      c->flow = body.flow;
      check_turn(c, n);
    }
    loop_heads(c, variables);
    body.flow = c->flow;
    exits.collect = 1;
    exits.entry = c->flow;
    Node *condition = n->kind == N_FOR ? n->b : n->a;
    Check done = body;
    if (condition) {
      check_statement_condition(&body, n, condition);
      done.flow = body.flow;
      check_narrow(&done, condition, 0);
      check_narrow(&body, condition, 1);
      if (condition->kind == N_BOOL && !condition->number) {
        body.unreachable = 1;
      }
    }
    int ended = check_statement(&body, n->kind == N_FOR ? n->d : n->b);
    int forever = !condition || (condition->kind == N_BOOL && condition->number);
    if (!forever) {
      loop_edge(&done, variables, 1);
    }
    terminal = forever && !exits.reached;
    /* A sole exit carries guards on members as well as assignments. Multiple
     * breaks have already been joined by check_record_exit. */
    if (!forever && exits.reached) {
      Check breaks = *c;
      breaks.flow = exits.flow;
      check_join_assignments(c, exits.entry, &done, exits.entry, &breaks);
    } else if (!terminal) {
      c->flow = forever ? exits.flow : done.flow;
    }
    if (n->kind == N_FOR && n->c) {
      check_expression(&body, n->c, NULL);
    }
    /* The step of a for loop also follows every continue. */
    if (!ended || (variables && variables->back)) {
      loop_edge(&body, variables, 0);
    }
    join_array_writes(c, &body, exits.entry);
    c->result = check_union(c->frontend, c->result, body.result);
    break;
  }
  default:
    break;
  }
  check_turn(c, n);
  return terminal;
}

typedef struct {
  FlowChange *change;
  uint32_t turn;
} FlowPoint;

/* Checks a branch that begins at BEFORE. What only runs in a branch that does not go on
 * changes nothing after it. */
static int check_branch(Check *c, Node *n, FlowPoint before, FlowPoint *after) {
  Frontend *f = c->frontend;
  f->flow_change = before.change;
  f->flow_turn = before.turn;
  int ended = check_statement(c, n);
  *after = ended ? before : (FlowPoint){f->flow_change, f->flow_turn};
  return ended;
}

/* An exported enum has a local declaration and a qualified alias for each
 * enclosing namespace. Reopenings merge the outermost alias. Use that exact
 * type as the widening target so equal values from other enums stay distinct. */
static void link_exported_enum(Frontend *f, Node *alias, Type *object) {
  if (!alias || alias->kind != N_TYPE || !(alias->flags & F_ENUM) || !object ||
      !object->syntax || object->syntax->kind != N_TYPE_OBJECT ||
      !(object->syntax->flags & F_ENUM)) {
    return;
  }
  while (alias->d && alias->d->kind == N_TYPE && (alias->d->flags & F_ENUM) &&
         alias->d->symbol) {
    alias = alias->d;
  }
  if (!alias->symbol) {
    return;
  }
  Type *parent = frontend_symbol_type(f, alias->symbol);
  for (Symbol *p = object->properties; p; p = p->next) {
    Type *literal = p->type;
    if (literal->kind == TYPE_LITERAL && literal->result != parent &&
        (literal->result ||
         (literal->syntax && literal->syntax->kind == N_TYPE_LITERAL &&
          literal->syntax->type_parameters))) {
      Type *member = frontend_primitive(f, TYPE_LITERAL);
      *member = *literal;
      member->result = parent;
      p->type = member;
    }
  }
}

/* A missing member diagnostic needs the shape of the literal receiver, including
 * its inferred method results. Only direct receiver reads can be resolved here
 * without replaying the sibling's control flow. */
static int unresolved_receiver_read(Check *c, Type *receiver, Node *expr) {
  while (expr && expr->kind == N_GET) {
    if (expr->a->kind == N_NAME && !strcmp(expr->a->text, "this")) {
      Type *known = check_known(c, expr->a);
      if (known && known != receiver) {
        return 0;
      }
      return !check_property(c->frontend, receiver, expr->text) &&
             !frontend_primitive_member(c->frontend, c->scope, receiver, expr->text);
    }
    expr = expr->a;
  }
  return 0;
}

static int receiver_dependent_result(Check *c, Type *receiver, Node *expr) {
  if (expr->kind != N_CALL) {
    return unresolved_receiver_read(c, receiver, expr);
  }
  if (expr->a->kind != N_NAME &&
      (expr->a->kind != N_GET || expr->a->a->kind != N_NAME)) {
    return 0;
  }
  /* The result of a call can also depend on the receiver through an
   * argument. Keep nested calls and contextual callbacks in body checking. */
  int dependent = 0;
  for (Node *arg = expr->items; arg; arg = arg->next) {
    if (arg->kind != N_GET && arg->kind != N_NAME) {
      return 0;
    }
    dependent |= unresolved_receiver_read(c, receiver, arg);
  }
  return dependent;
}

static Type *literal_return(Check *c, Node *fn, Node *stmt, Node *resolving) {
  if (stmt->type) {
    return stmt->type;
  }
  Node *self = fn->items;
  Node *shape = self->annotation;
  Type *receiver = fn->type->receiver;
  if (!receiver || receiver->syntax != shape ||
      !unresolved_receiver_read(c, receiver, stmt->a)) {
    return NULL;
  }
  /* Resolving a signature already required by the receiver closes a cycle.
   * Keep the error result on the return statement while resolving siblings. */
  stmt->type = frontend_primitive(c->frontend, TYPE_ANY);

  /* TypeScript abbreviates a diagnostic shape after 160 characters,
   * retaining the last property. Elided members have no demand for a
   * signature yet and will be checked normally in their own scope. */
  enum { display_limit = 160 };

  char display[2 * display_limit + 1] = "{ ";
  size_t length = 2;
  for (Node *field = shape->items; field; field = field->next) {
    if (length > display_limit) {
      Node *last = field;
      size_t omitted = 0;
      while (last->next) {
        last = last->next;
        omitted++;
      }
      if (omitted > 3) {
        field = last;
        if (length < sizeof display) {
          length += snprintf(display + length, sizeof display - length,
                             "... %zu more ...; ", omitted);
        }
      }
    }
    Node *other = field->b;
    if (length < sizeof display) {
      const char *kind = "...", *name = "";
      if (other && other->kind == N_NAME && other->text) {
        kind = "typeof ";
        name = other->text;
      } else if (other && other->kind == N_FUNCTION) {
        Node *params = other->items;
        if (params && params->annotation == shape) {
          params = params->next;
        }
        kind = params ? "(...) => ..." : "() => ...";
      }
      length += snprintf(display + length, sizeof display - length, "%s: %s%s; ",
                         field->text ? field->text : "...", kind, name);
    }
    if (!other || other->kind != N_FUNCTION || other->annotation || !other->items ||
        other->items->annotation != shape ||
        (other->flags & (F_CHECKED | F_ASYNC | F_GENERATOR)) || !other->a ||
        other->a->kind != N_BLOCK) {
      continue;
    }
    Node *tail = other->a->items;
    while (tail && tail->next) {
      tail = tail->next;
    }
    if (!tail || tail->kind != N_RETURN || !tail->a || tail->type ||
        !receiver_dependent_result(c, receiver, tail->a)) {
      continue;
    }
    Check sibling = {
        .frontend = c->frontend, .scope = other->scope, .execution = other->scope};
    Type *signature = frontend_infer(c->frontend, other->scope, other);
    if (signature->receiver != receiver || !signature->result) {
      continue;
    }
    if (resolving == shape) {
      /* The receiver is already being expanded. Reuse the provisional
       * signature instead of recursively requesting its shape again. */
      tail->type = signature->result;
    } else if (tail->a->kind == N_GET) {
      literal_return(&sibling, other, tail, shape);
    }
  }
  source_diagnostic(fn->source, self->a->start,
                    "TS7023: Function implicitly has return type 'any' because its "
                    "return expression refers back to the receiver %s}.",
                    display);
  check_expression(c, stmt->a, NULL);
  return stmt->type;
}

int check_statement(Check *c, Node *n) {
  if (!n) {
    return 0;
  }
  Scope *previous = c->scope;
  if (n->scope) {
    c->scope = n->scope;
  }
  int terminal = 0;
  /* A statement label names a break target; loops and continue statements
   * also resolve labels that name an enclosing iteration. */
  CheckLabel label = {.name = n->text, .loopish = 0, .next = c->labels};
  int labeled = 0;
  if (n->text && (n->kind == N_BLOCK || n->kind == N_FOR || n->kind == N_FOR_IN ||
                  n->kind == N_FOR_OF || n->kind == N_WHILE || n->kind == N_DO ||
                  n->kind == N_SWITCH)) {
    label.loopish = n->kind != N_BLOCK;
    c->labels = &label;
    labeled = 1;
  }
  switch (n->kind) {
  case N_BLOCK: {
    int implicit_this = c->implicit_this;
    BreakTarget exits = {.collect = 1, .entry = c->flow};
    label.breaks = &exits;
    if (n->declaring_class) {
      /* A lowered static initializer has its own class receiver. */
      c->implicit_this = 0;
    }
    // Signatures are hoisted; captured const initializers need their checked
    // types before deferred bodies are checked. Do not inherit later flow.
    Check declarations = *c;
    DeferredBlock deferred = {c->deferred, &declarations, c->scope};
    c->deferred = declarations.deferred = &deferred;
    for (Node *item = n->items; item; item = item->next) {
      if (item->kind == N_FUNCTION && item->annotation && item->type_parameters) {
        check_expression(&declarations, item, NULL);
      } else if (item->kind != N_FUNCTION && item->kind != N_TYPE) {
        terminal |= check_statement(c, item);
      }
    }
    for (Node *item = n->items; item; item = item->next) {
      if (item->kind == N_FUNCTION) {
        check_expression(&declarations, item, NULL);
      } else if (item->kind == N_TYPE) {
        // Earlier uses resolve aliases on demand. Checking unused aliases
        // here lets typeof see the checked results of preceding functions.
        check_statement(&declarations, item);
      }
    }
    c->deferred = deferred.outer;
    c->implicit_this = implicit_this;
    if (exits.reached) {
      if (!terminal) {
        check_record_exit(c, &exits);
      }
      c->flow = exits.flow;
    }
    if (labeled) {
      check_turn(c, n);
    }
    break;
  }
  case N_VARIABLES:
    for (Node *b = n->items; b; b = b->next) {
      check_binding(c, b);
      check_effects(c, b);
    }
    /* Enum member values carry their declaration's identity even when
     * the enclosing enum is never used in a type annotation. */
    if (n->next && n->next->kind == N_TYPE && (n->next->flags & F_ENUM) &&
        n->next->symbol) {
      frontend_symbol_type(c->frontend, n->next->symbol);
      if (n->next->d && n->items && n->items->a && n->items->a->symbol) {
        link_exported_enum(c->frontend, n->next,
                           frontend_symbol_type(c->frontend, n->items->a->symbol));
      }
    }
    break;
  case N_EXPR: {
    Type *result = check_expression(c, n->a, NULL);
    if (n->flags & F_NAMESPACE) {
      Type *target = frontend_symbol_type(c->frontend, n->a->items->symbol);
      target->properties = result->properties;
      if (result->syntax && result->syntax->kind == N_TYPE_OBJECT &&
          (result->syntax->flags & F_ENUM)) {
        target->syntax = result->syntax;
        link_exported_enum(c->frontend, n->next, target);
      }
    }
    check_assertion(c, n->a);
    /* As in TypeScript, only a declared `never` ends the flow of its caller. */
    Symbol *callee = n->a->kind == N_CALL ? frontend_resolve(n->a->a->symbol) : NULL;
    Node *bound = callee ? callee->declaration : NULL;
    bound = bound && bound->kind == N_BIND && !bound->annotation ? bound->b : NULL;
    terminal = n->a->kind == N_CALL && result->kind == TYPE_NEVER &&
               !(bound && bound->kind == N_FUNCTION && !bound->annotation);
    break;
  }
  case N_RETURN: {
    Type *expected = c->expected_result;
    if (c->in_async && expected && expected->kind == TYPE_PROMISE) {
      expected = expected->element;
    }
    /* The state machine returns a synthetic record. Compare it structurally
     * after attaching the iterator method, without excess-property checks. */
    Node *fn = c->scope ? c->scope->owner : NULL;
    int generator = fn && fn->kind == N_FUNCTION && (fn->flags & F_GENERATOR);
    size_t before = c->frontend->arena.diagnostic_count;
    Node *self = fn && fn->kind == N_FUNCTION ? fn->items : NULL;
    Type *cached = !expected && !generator && !c->in_async && self &&
                           self->start == fn->start && self->annotation &&
                           self->annotation->kind == N_TYPE_OBJECT &&
                           !(self->annotation->flags & F_CLASS) && fn->type &&
                           fn->type->implicit_receiver
                       ? literal_return(c, fn, n, NULL)
                       : NULL;
    Type *value = cached      ? cached
                  : generator ? check_expression(c, n->a, NULL)
                  : !n->a && expected && expected->kind != ZX_VOID
                      ? frontend_undefined(c->frontend)
                  : c->in_async ? check_await_operand(c, n->a, expected)
                                : check_expression(c, n->a, expected);
    /* Recovery at a use site must not erase the inferred return signature. */
    if (n->a && (n->a->flags & F_UNASSIGNED_READ) && n->a->symbol &&
        value->kind == TYPE_ANY) {
      value = frontend_symbol_type(c->frontend, n->a->symbol);
    }
    Type *returned = c->in_async ? frontend_awaited(c->frontend, value) : value;
    Scope *function = c->scope;
    while (function && (!function->owner || function->owner->kind != N_FUNCTION)) {
      function = function->parent;
    }
    /* Contextual block returns contribute to the inferred signature. Only a
     * declared result is checked at each return statement. */
    int constructor = function && (function->owner->flags & F_CLASS);
    if (expected && generator && fn->annotation &&
        before == c->frontend->arena.diagnostic_count) {
      check_generator_return(c->frontend, fn, returned, expected);
    } else if (expected && function && (constructor || function->owner->annotation) &&
               expected->kind != ZX_VOID && !(constructor && !n->a) &&
               (before == c->frontend->arena.diagnostic_count ||
                (n->a && n->a->kind == N_BINARY)) &&
               !check_assignable(returned, expected, 0)) {
      if (n->a && n->a->kind == N_CONDITIONAL && !c->in_async) {
        require_type(n->a->b, n->a->b->type, expected);
        require_type(n->a->c, n->a->c->type, expected);
      } else {
        require_type(n, returned, expected);
      }
    }
    if (n->a && expected && expected->kind != ZX_VOID) {
      /* A constructor return must also be compatible with the instance.
       * The diagnostic belongs to the source return, not the class factory. */
      if (constructor && !check_assignable(returned, expected, 0)) {
        source_diagnostic(n->source, n->start,
                          "TS2409: Return type of constructor signature must be "
                          "assignable to the instance type of the class.");
      }
    }
    if (c->returns && !c->unreachable) {
      check_record_exit(c, c->returns);
    }
    c->result = check_union(c->frontend, c->result, returned);
    terminal = 1;
    break;
  }
  case N_IF: {
    check_statement_condition(c, n, n->a);
    Check yes = part_of(c), no = yes;
    if (n->a->kind == N_BOOL) {
      yes.unreachable |= !n->a->number;
      no.unreachable |= !!n->a->number;
    }
    check_narrow(&yes, n->a, 1);
    check_narrow(&no, n->a, 0);
    FlowPoint before = {c->frontend->flow_change, c->frontend->flow_turn}, left, right;
    int a = check_branch(&yes, n->b, before, &left);
    int b = check_branch(&no, n->c, before, &right);
    check_join_changes(c, before.change, left.change, right.change);
    c->frontend->flow_turn = left.turn > right.turn ? left.turn : right.turn;
    c->result = check_union(c->frontend, c->result, yes.result);
    c->result = check_union(c->frontend, c->result, no.result);
    if (a && !b) {
      c->flow = no.flow;
    } else if (b && !a) {
      c->flow = yes.flow;
    } else if (!a && !b) {
      // An implicit else can narrow a binding just as a write in the body can.
      Narrow *base = c->flow;
      check_join_assignments(c, base, &yes, base, &no);
      check_join_writes(c, base, &yes, &no);
      /* An array may acquire its first element only in the else arm. */
      join_array_writes(c, &no, base);
    }
    terminal = n->a->kind == N_BOOL ? (n->a->number ? a : b) : a && b;
    break;
  }
  case N_SWITCH: {
    Type *subject = switch_type(c, n->a, NULL);
    BreakTarget exits = {.collect = 1, .entry = c->flow};
    int has_default = 0, terminated = 1;
    Check branch = part_of(c);
    branch.scope = n->b->scope;
    branch.break_target = label.breaks = &exits;
    branch.loop_breaks = NULL;
    Check declarations = branch, remaining = branch;
    for (Node *item = n->b->items; item; item = item->next) {
      if (item->kind == N_CASE) {
        Check fallthrough = branch;
        branch.flow = c->flow;
        if (item->a) {
          Type *test = switch_type(&branch, item->a, subject);
          if (!case_overlaps(subject, test)) {
            source_range_diagnostic(
                item->source, item->name_start ? item->name_start : item->a->start,
                item->end, "TS2678: case expression is not comparable to switch value");
          }
          Node equal = {.kind = N_BINARY, .text = "===", .a = n->a, .b = item->a};
          int chosen = n->a->kind == N_BOOL, is = chosen ? !!n->a->number : 1;
          Node *match = chosen ? item->a : &equal; /* As in switch (true). */
          check_narrow(&branch, match, is);
          check_narrow(&remaining, match, !is);
        } else {
          branch.flow = remaining.flow;
          has_default = 1;
        }
        /* A label admits both a direct match and any path that continued
         * from the previous clause, including writes made on that path. */
        if (!terminated) {
          Check direct = branch;
          branch.flow = c->flow;
          check_join_flow(&branch, &direct, &fallthrough);
        }
        terminated = 0;
      } else if (item->kind != N_FUNCTION) {
        terminated |= check_statement(&branch, item);
      }
    }
    for (Node *item = n->b->items; item; item = item->next) {
      if (item->kind == N_FUNCTION) {
        check_expression(&declarations, item, NULL);
      }
    }
    c->result = check_union(c->frontend, c->result, branch.result);
    if (!terminated) {
      check_record_exit(&branch, &exits);
    }
    if (!has_default && !exhausted(&remaining, n->a) &&
        !(n->a->kind == N_BINARY && covered_literals(subject, n->b->items))) {
      check_record_exit(&remaining, &exits);
    }
    terminal = !exits.reached;
    if (exits.reached) {
      c->flow = exits.flow;
    } else if (!has_default) {
      /* The unmatched path through an exhaustive switch narrows the
       * discriminant to never, including in a following assertion. */
      c->flow = remaining.flow;
    }
    check_changes(c, n, 0); /* Also what led to a break. */
    break;
  }
  case N_DO:
  case N_FOR_OF:
  case N_FOR_IN:
  case N_WHILE:
  case N_FOR:
    terminal = check_settled_loop(c, n, labeled ? &label : NULL);
    break;
  case N_THROW:
    check_expression(c, n->a, NULL);
    terminal = 1;
    break;
  case N_TRY: {
    Check body = part_of(c), catch_branch = body, finish = body;
    int caught = check_statement(&body, n->a);
    check_turn(c, n);
    if (n->b && (n->b->kind == N_OBJECT || n->b->kind == N_ARRAY)) {
      /* The thrown value is unknown before destructuring. An explicit any
       * permits dynamic reads. An invalid annotation was diagnosed at parse time. */
      Node *annotation = n->b->annotation;
      int unknown =
          !annotation || (annotation->text && !strcmp(annotation->text, "unknown"));
      catch_branch.scope = n->b->scope;
      check_pattern(&catch_branch, n->b,
                    frontend_primitive(c->frontend, unknown ? TYPE_UNKNOWN : TYPE_ANY),
                    1);
    }
    int handled = n->c ? check_statement(&catch_branch, n->c) : 0;
    /* A generated catch defers its exception to the disposal stack. It
     * cannot reach the statement after finally, even if cleanup succeeds. */
    if (n->flags & F_DISPOSAL_GUARD) {
      handled = 1;
    }
    check_turn(c, n);
    if (n->d) {
      finally_locals(&finish, c->flow, &body);
      finally_locals(&finish, c->flow, &catch_branch);
    }
    Narrow *finish_base = finish.flow;
    int finalized = n->d ? check_statement(&finish, n->d) : 0;
    c->result = check_union(c->frontend, c->result, body.result);
    c->result = check_union(c->frontend, c->result, catch_branch.result);
    c->result = check_union(c->frontend, c->result, finish.result);
    // Finally also runs on exceptional exits, so check it from the entry
    // flow. Its assignments take precedence on every normal exit.
    Narrow *base = c->flow;
    check_join_assignments(c, base, &finish, finish_base, NULL);
    if (!caught) {
      check_join_assignments(c, base, &body, base,
                             n->c && !handled ? &catch_branch : NULL);
    } else if (n->c && !handled) {
      check_join_assignments(c, base, &catch_branch, base, NULL);
    }
    check_turn(c, n);
    terminal = finalized || (caught && (!n->c || handled));
    break;
  }
  case N_BREAK:
  case N_CONTINUE:
    if (!n->text && !c->unreachable) {
      loop_edge(c, n->kind == N_BREAK ? c->loop_breaks : c->loop_repeats,
                n->kind == N_BREAK);
    }
    if (n->text) {
      CheckLabel *found = NULL;
      for (CheckLabel *l = c->labels; l; l = l->next) {
        if (!strcmp(l->name, n->text)) {
          found = l;
          break;
        }
      }
      if (!found || (n->kind == N_CONTINUE && !found->loopish)) {
        source_diagnostic(n->source, n->start,
                          "TS1116: A %s statement can only jump to a label of an "
                          "enclosing statement.",
                          n->kind == N_BREAK ? "break" : "continue");
      } else if (!c->unreachable) {
        BreakTarget *target = n->kind == N_BREAK ? found->breaks : found->repeats;
        found->exits |= n->kind == N_BREAK;
        loop_edge(c, found->variables, n->kind == N_BREAK);
        if (target) {
          check_record_exit(c, target);
        }
      }
    } else if (n->kind == N_BREAK && c->break_target) {
      if (!c->unreachable) {
        check_record_exit(c, c->break_target);
      }
    } else if (n->kind == N_CONTINUE && c->continue_target) {
      if (!c->unreachable) {
        check_record_exit(c, c->continue_target);
      }
    } else if (!c->in_loop) {
      source_diagnostic(n->source, n->start,
                        n->kind == N_BREAK
                            ? "TS1105: A 'break' statement can only be used within an "
                              "enclosing iteration or switch statement."
                            : "TS1104: A 'continue' statement can only be used within "
                              "an enclosing iteration statement.");
    }
    terminal = 1;
    break;
  case N_EXPORT:
    if (n->flags & F_DEFAULT) {
      Type *t = check_expression(c, n->a, NULL);
      if (n->symbol) {
        n->symbol->type = t;
      }
    }
    break;
  case N_FUNCTION:
    check_expression(c, n, NULL);
    break;
  case N_TYPE:
  case N_INTERFACE:
    frontend_symbol_type(c->frontend, n->symbol);
    break;
  case N_EMPTY:
    if ((n->flags & F_OMITTED) && n->text) {
      source_diagnostic(
          n->source, n->start,
          "TS7010: '%s' lacks a return-type annotation and implicitly has an "
          "'any' return type.",
          n->text);
    }
    break;
  case N_IMPORT:
    break;
  default:
    source_error(n->source, n->start, "unsupported statement in type checking");
  }
  if (labeled) {
    c->labels = label.next;
    terminal &= !label.exits;
  }
  c->scope = previous;
  return terminal;
}

/* Resolve documentation against the bound module, including forward
 * declarations. JSDoc names never add runtime bindings. */
static Node *jsdoc_declared(Node *list, const char *name) {
  for (Node *d = list; d; d = d->next) {
    if (d->text && !strcmp(d->text, name)) {
      return d;
    }
  }
  return NULL;
}

/* Only pass closed JSDoc types to the ordinary relation checker. Names
 * inside an open type may belong to a different template environment. */
static int jsdoc_closed_type(Node *n, unsigned depth) {
  if (!n || depth >= 64) {
    return 0;
  }
  switch (n->kind) {
  case N_TYPE_LITERAL:
    return 1;
  case N_TYPE_NAME:
    return !n->items && typescript_predefined_type(n->text);
  case N_TYPE_ARRAY:
    return jsdoc_closed_type(n->a, depth + 1);
  case N_TYPE_UNION:
    return jsdoc_closed_type(n->a, depth + 1) && jsdoc_closed_type(n->b, depth + 1);
  case N_TYPE_OBJECT:
    if (n->a || n->b || n->c) {
      return 0;
    }
    for (Node *prop = n->items; prop; prop = prop->next) {
      if (!prop->text || prop->d || (prop->flags & F_MAPPED) ||
          !jsdoc_closed_type(prop->annotation, depth + 1)) {
        return 0;
      }
    }
    return 1;
  default:
    return 0;
  }
}

static void jsdoc_constraints(Frontend *f, Scope *scope, Node *ref, Node *decl) {
  Node *param = decl ? decl->type_parameters : NULL;
  for (Node *arg = ref->items; arg && param; arg = arg->next, param = param->next) {
    Node *bound = param->annotation;
    if (bound && bound->kind == N_TYPE_NAME && !bound->items &&
        !typescript_predefined_type(bound->text)) {
      Node *alias = jsdoc_declared(ref->source->jsdoc_types, bound->text);
      if (alias && !alias->type_parameters) {
        bound = alias->annotation;
      }
    }
    if (!jsdoc_closed_type(bound, 0) || !jsdoc_closed_type(arg, 0)) {
      continue;
    }
    Type *value = frontend_type(f, scope, arg);
    Type *constraint = frontend_type(f, scope, bound);
    if (!check_assignable(value, constraint, 0)) {
      Node site = {.source = ref->source,
                   .kind = arg->kind,
                   .start = ref->name_start + arg->start};
      if (check_missing_properties(&site, value, constraint)) {
        continue;
      }
      source_diagnostic(site.source, site.start,
                        "TS2344: Type argument violates the constraint on '%s'.",
                        param->text);
    }
  }
}

static int jsdoc_namespace(Node *list, const char *name, size_t length) {
  for (Node *d = list; d; d = d->next) {
    if (d->text && !strncmp(d->text, name, length) && d->text[length] == '.') {
      return 1;
    }
  }
  return 0;
}

static int jsdoc_module_value(Node *expr) {
  while (expr && expr->kind == N_GET && !(expr->flags & F_OPTIONAL)) {
    expr = expr->a;
  }
  return expr && expr->kind == N_CALL && expr->a && expr->a->kind == N_NAME &&
         !strcmp(expr->a->text, "require");
}

static int jsdoc_has_exports(SourceModule *m) {
  for (Node *n = m->tree->items; n; n = n->next) {
    Node *expr = n->kind == N_EXPR ? n->a : NULL;
    if (!expr || expr->kind != N_BINARY || strcmp(expr->text, "=")) {
      continue;
    }
    for (Node *lhs = expr->a; lhs && lhs->kind == N_GET; lhs = lhs->a) {
      if (lhs->a->kind == N_NAME && !lhs->a->symbol &&
          (!strcmp(lhs->a->text, "exports") ||
           (!strcmp(lhs->a->text, "module") && !strcmp(lhs->text, "exports")))) {
        return 1;
      }
    }
  }
  return 0;
}

/* Compare known instance members only. An unresolved base may supply a
 * missing member, so it cannot prove that an implementation is incomplete. */
static void jsdoc_implementation(Frontend *f, Scope *scope, Node *ref, Node *contract,
                                 int class_type) {
  Node *shape = ref->a;
  int missing = !class_type && contract->a && contract->a->kind == N_TYPE_FUNCTION;
  for (Node *need = contract->items; need; need = need->next) {
    if (!need->text || (need->flags & (F_MAPPED | F_PRIVATE))) {
      continue;
    }
    Node *base = shape, *found = NULL;
    while (!found && base && base->kind == N_TYPE_OBJECT) {
      for (Node *prop = base->items; prop; prop = prop->next) {
        if (!strcmp(prop->text, need->text)) {
          found = prop;
          break;
        }
      }
      base = base->a;
    }
    if (!found) {
      if (!base && !(need->flags & F_OPTIONAL)) {
        missing = 1;
      }
      continue;
    }
    Node *want = need->annotation, *have = found->annotation;
    if (!want || !have) {
      continue;
    }
    if (want->kind == N_TYPE_FUNCTION && have->kind == N_TYPE_FUNCTION) {
      want = want->a;
      have = have->a;
      if (!want || !have ||
          (want->kind == N_TYPE_NAME && !strcmp(want->text, "void"))) {
        continue;
      }
    }
    if (want->kind == N_TYPE_NAME && have->kind == N_TYPE_NAME &&
        typescript_predefined_type(want->text) &&
        typescript_predefined_type(have->text) &&
        !check_assignable(frontend_type(f, scope, have), frontend_type(f, scope, want),
                          0)) {
      source_diagnostic(ref->source, found->start,
                        "TS2416: Property '%s' in type '%s' is not assignable to the "
                        "same property in base type '%s'.",
                        need->text, shape->text, ref->text);
    }
  }
  if (missing) {
    source_diagnostic(ref->source, shape->start,
                      class_type
                          ? "TS2720: Class '%s' incorrectly implements class '%s'."
                          : "TS2420: Class '%s' incorrectly implements interface '%s'.",
                      shape->text, ref->text);
  }
}

static void check_jsdoc_names(Frontend *f, SourceModule *m) {
  Source *s = m->tree->source;
  for (Node *ref = s->jsdoc_references; ref; ref = ref->next) {
    const char *name = ref->text;
    if (ref->kind == N_BIND) {
      continue;
    }
    if (ref->kind == N_CALL) {
      Symbol *value =
          ref->a->symbol ? ref->a->symbol : frontend_find(m->scope, name, 0);
      if (f->exclude_dom && !ref->symbol &&
          (!value || value->scope == f->builtins || value->builtin == -2)) {
        source_diagnostic(s, ref->start,
                          "TS2584: Cannot find name '%s' in the selected libraries.",
                          name);
      }
      continue;
    }
    if (ref->kind == N_TYPE_PARAMETER) {
      jsdoc_constraints(f, m->scope, ref, ref);
      continue;
    }
    if (ref->kind == N_INTERFACE) {
      Symbol *sym = frontend_find(m->scope, name, 1);
      Node *decl = sym ? sym->declaration : NULL;
      if (ref->b) {
        jsdoc_implementation(f, m->scope, ref, ref->b, 1);
      } else if (decl && decl->annotation && decl->annotation->kind == N_TYPE_OBJECT) {
        jsdoc_implementation(f, m->scope, ref, decl->annotation,
                             !!(decl->annotation->flags & F_CLASS));
      } else if (!sym && !frontend_find(m->scope, name, 0) &&
                 !jsdoc_declared(s->jsdoc_types, name)) {
        source_diagnostic(s, ref->start, "TS2304: Cannot find name '%s'.", name);
      }
      continue;
    }
    if (ref->kind == N_NAME) {
      if (!ref->symbol && !ref->a->symbol && !frontend_find(m->scope, name, 0)) {
        Symbol *type = frontend_find(m->scope, name, 1);
        Node *decl = type && type->scope != f->library && type->scope != f->builtins
                         ? type->declaration
                         : NULL;
        if (decl && decl->kind == N_TYPE && (decl->flags & F_TEMPLATE) &&
            decl->annotation && (decl->annotation->flags & F_CLASS)) {
          continue;
        }
        if (decl && (decl->kind == N_INTERFACE || decl->kind == N_TYPE)) {
          source_diagnostic(
              s, ref->start,
              "TS2693: '%s' only refers to a type, but is being used as a value here.",
              name);
          continue;
        }
        source_diagnostic(s, ref->start, "TS2304: Cannot find name '%s'.", name);
      }
      continue;
    }
    Node *local = jsdoc_declared(ref->a, name);
    if (!local) {
      local = jsdoc_declared(s->jsdoc_types, name);
    }
    if (local) {
      jsdoc_constraints(f, m->scope, ref, local);
      continue;
    }
    if (jsdoc_declared(ref->type_parameters, name) || !strcmp(name, "this") ||
        !strcmp(name, "function") || !strcmp(name, "Function") ||
        !strcmp(name, "BigInt") || !strcmp(name, "Undefined") ||
        !strcmp(name, "Null") || !strcmp(name, "Void")) {
      continue;
    }
    Symbol *type = frontend_find(m->scope, name, 1);
    if (type && type->scope != f->builtins && type->scope != f->library) {
      jsdoc_constraints(f, m->scope, ref, type->declaration);
      continue;
    }
    const char *dot = strrchr(name, '.');
    if (dot && (jsdoc_namespace(ref->a, name, dot - name) ||
                jsdoc_namespace(s->jsdoc_types, name, dot - name))) {
      source_diagnostic(s, ref->start + (dot - name) + 1,
                        "TS2694: Namespace '%.*s' has no exported member '%s'.",
                        (int)(dot - name), name, dot + 1);
      continue;
    }
    Symbol *value = frontend_find(m->scope, name, 0);
    Node *decl = value ? value->declaration : NULL;
    if (decl &&
        ((decl->flags & F_CLASS) || decl->kind == N_IMPORT ||
         (decl->kind == N_BIND && decl->b &&
          ((decl->a && decl->a->kind == N_NAME && jsdoc_module_value(decl->b)) ||
           parse_class_factory(decl->b))))) {
      continue;
    }

    /* Intrinsic generic types have no lexical declaration for spelling
     * suggestions or for checking omitted arguments. */
    static const struct {
      const char *name;
      int arity;
    } generics[] = {{"Map", 2},
                    {"ReadonlyMap", 2},
                    {"WeakMap", 2},
                    {"Record", 2},
                    {"Array", 1},
                    {"ReadonlyArray", 1},
                    {"Promise", 1},
                    {"PromiseLike", 1},
                    {"Set", 1},
                    {"ReadonlySet", 1},
                    {"WeakSet", 1},
                    {"Pick", 2},
                    {"Omit", 2},
                    {"Exclude", 2},
                    {"Extract", 2},
                    {"Partial", 1},
                    {"Required", 1},
                    {"Readonly", 1},
                    {"NonNullable", 1},
                    {"Parameters", 1},
                    {"ConstructorParameters", 1},
                    {"ReturnType", 1},
                    {"InstanceType", 1},
                    {"Awaited", 1},
                    {"NoInfer", 1},
                    {"ThisParameterType", 1}};

    int arity = 0;
    const char *suggestion = NULL;
    for (size_t i = 0; i < sizeof generics / sizeof *generics; i++) {
      const char *canonical = generics[i].name;
      if (!strcmp(name, canonical)) {
        arity = generics[i].arity;
      } else if (!type && !value && toupper((unsigned char)*name) == *canonical &&
                 !strcmp(name + 1, canonical + 1)) {
        suggestion = canonical;
      }
    }
    if (suggestion) {
      source_diagnostic(s, ref->start,
                        "TS2552: Cannot find name '%s'. Did you mean '%s'?", name,
                        suggestion);
      continue;
    }
    if (arity) {
      int count = 0;
      for (Node *arg = ref->items; arg; arg = arg->next) {
        count++;
      }
      if (count == arity) {
        continue;
      }
      source_diagnostic(s, ref->start,
                        "TS2314: Generic type '%s' requires %d type argument(s).", name,
                        arity);
      continue;
    }
    if (!strcmp(name, "exports") && !value && jsdoc_has_exports(m)) {
      source_diagnostic(
          s, ref->start,
          "TS2749: '%s' refers to a value, but is being used as a type here.", name);
      continue;
    }
    Node *use = source_node(s, N_TYPE_NAME, ref->start);
    use->text = name;
    size_t count = f->arena.diagnostic_count;
    frontend_type(f, m->scope, use);
    if (ref->b && !type && f->arena.diagnostic_count > count) {
      source_diagnostic(s, ref->start,
                        "TS8030: The type of a function declaration must match the "
                        "function's signature.");
    }
  }
}

void frontend_check(Frontend *f, SourceModule *module) {
  /* JavaScript strict signature checks run during parsing and binding.
   * A JavaScript module uses dynamic values. Binding still resolves lexical
   * names and lowering infers the representations needed for ZX dispatch.
   * Host web scripts have their own synthetic bindings and checking rules. */
  if (frontend_javascript(module)) {
    if (f->arena.check_js && module->tree->source->jsdoc_references) {
      int checking = f->checking;
      f->checking = 1;
      check_jsdoc_names(f, module);
      f->checking = checking;
    }
    return;
  }
  Check check = {.frontend = f, .scope = module->scope};
  for (Node *item = module->tree->items; item; item = item->next) {
    /* Compiler-injected dependencies leave a global script in script scope. */
    if (item->kind == N_IMPORT || item->kind == N_EXPORT || (item->flags & F_EXPORT)) {
      module->scope->external_module = 1;
      check.external_module = 1;
      break;
    }
  }
  check.may_wait = check.in_async = 1; /* Every file is a module, which can wait. */
  /* Resolve forward references on demand. Eagerly walking the reverse
   * symbol list can report errors from later declarations before earlier ones. */
  check_prepare_flow(&check, module->tree);
  f->flow_change = NULL;
  f->checking = 1;
  check_statement(&check, module->tree);
  f->checking = 0;
}
