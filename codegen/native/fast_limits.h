#ifndef ZIRAN_NATIVE_FAST_LIMITS_H
#define ZIRAN_NATIVE_FAST_LIMITS_H

/* Products that a loop checks once, before it starts.
 *
 * In `a[y * width + x]` the product stays far below 2^50 for every array there can be.
 * To be sure without looking at each one, the loop adds up when it starts how far
 * everything that takes part can get: what a variable starts with, the numbers its
 * steps are compared with, and the steps. */

enum { FAST_REACHES = 64, FAST_REACH_DEPTH = 16 };

typedef struct {
  FastText text; /* The size as a double, when WRITE is set. */
  double guess;
  uint32_t open; /* The outermost variable on the way here that it goes back to. */
} FastReach;

typedef struct {
  const FastWeb *path[FAST_REACH_DEPTH];
  uint32_t depth, steps;
  int write;
} FastReaching;

static int fast_reach(FastLoop *l, FastReaching *r, const FastWeb *w, FastReach *to);

static void fast_reach_add(FastLoop *l, FastReaching *r, FastReach *to,
                           const FastReach *more, const char *how) {
  if (r->write) {
    to->text = fast_emit(l, "%s double %s, %s", how, to->text.s, more->text.s);
  }
  to->guess =
      *how == 'f' && how[1] == 'm' ? to->guess * more->guess : to->guess + more->guess;
  to->open = more->open < to->open ? more->open : to->open;
}

static FastReach fast_reach_of(double size) {
  return (FastReach){fast_literal(size), size, FAST_NONE};
}

/* Whether a comparison before PC keeps the sum there from going on for ever: what is
 * added to operand K moves it UP or down. OTHER is what it was compared with. */
static int fast_stops(FastLoop *l, FastReaching *r, uint32_t pc, uint32_t k, int up,
                      FastReach *other) {
  uint64_t known = l->known ? l->known[pc - l->head] : 0;
  for (uint32_t n = 0; known; n++, known >>= 1) {
    uint32_t at = l->guards[n / FAST_FACTS], side;
    int relation = known & 1 ? fast_fact(l, n, fast_at(l, pc, k), &side) : -1;
    double c;
    if (relation < 0 || (relation < 2) != up) {
      continue;
    }
    if (fast_constant(l, at, side, &c)) {
      if (!(fabs(c) <= fast_far)) {
        continue;
      }
      *other = fast_reach_of(fabs(c));
      return 1;
    }
    const FastWeb *o = fast_at(l, at, side);
    if (!fast_whole_class(o) && n % FAST_FACTS >= 2) {
      continue; /* It may not be a number at all. */
    }
    uint32_t depth = r->depth;
    if (fast_reach(l, r, o, other) && other->open == FAST_NONE) {
      return 1;
    }
    r->depth = depth;
  }
  return 0;
}

/* How far operand K of PC gets. */
static int fast_reach_operand(FastLoop *l, FastReaching *r, uint32_t pc, uint32_t k,
                              FastReach *to) {
  double c;
  if (fast_constant(l, pc, k, &c)) {
    *to = fast_reach_of(fabs(c));
    return fabs(c) <= fast_far;
  }
  return fast_reach(l, r, fast_at(l, pc, k), to);
}

/* How far the result of PC gets. */
static int fast_reach_result(FastLoop *l, FastReaching *r, uint32_t pc, FastReach *to) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t first, last;
  FastReach more;
  double low, high, c;
  if (op->op == ZX_OP_MOVE || op->op == ZX_OP_TYPED_SELECT || fast_source(l, op)) {
    fast_copies(l, op, &first, &last);
    if (!fast_reach_operand(l, r, pc, first, to)) {
      return 0;
    }
    if (last != first) {
      if (!fast_reach_operand(l, r, pc, last, &more)) {
        return 0;
      }
      fast_reach_add(l, r, to, &more, "fadd");
    }
    return 1;
  }
  if (op->op == ZX_OP_ARITH && op->args[1] <= 2) {
    if (!fast_reach_operand(l, r, pc, 2, to) ||
        !fast_reach_operand(l, r, pc, 3, &more)) {
      return 0;
    }
    if (op->args[1] < 2 && to->open != FAST_NONE && fast_constant(l, pc, 3, &c)) {
      /* A step of a variable that comes back here. */
      FastReach other;
      if (!fast_stops(l, r, pc, 2, (c > 0) == !op->args[1], &other)) {
        return 0;
      }
      fast_reach_add(l, r, to, &other, "fadd");
    } else if (to->open != FAST_NONE || more.open != FAST_NONE) {
      return 0;
    }
    fast_reach_add(l, r, to, &more, op->args[1] == 2 ? "fmul" : "fadd");
    return 1;
  }
  if (!fast_whole_class(fast_at(l, pc, 0)) ||
      (fast_whole(l, pc, &low, &high), !(low <= high))) {
    return 0;
  }
  *to = fast_reach_of(fmax(fabs(low), fabs(high)));
  return to->guess <= 65536;
}

/* How far variable W gets while the loop runs. */
static int fast_reach(FastLoop *l, FastReaching *r, const FastWeb *w, FastReach *to) {
  *to = fast_reach_of(0);
  for (uint32_t i = 0; i < r->depth; i++) {
    if (r->path[i] == w) {
      to->open = i;
      return 1;
    }
  }
  if (r->depth == FAST_REACH_DEPTH || r->steps == FAST_REACHES) {
    return 0;
  }
  r->steps++;
  if (w->entry) {
    if (w->cls != FAST_INT && (w->cls != FAST_NUMBER || w->set)) {
      return 0;
    }
    if (r->write) {
      FastText x = fast_load(l, w, w->cls == FAST_INT ? "i32" : "double");
      x = w->cls == FAST_INT ? fast_emit(l, "sitofp i32 %s to double", x.s) : x;
      FastText below = fast_emit(l, "fcmp olt double %s, 0.0", x.s);
      FastText turned = fast_emit(l, "fneg double %s", x.s);
      to->text =
          fast_emit(l, "select i1 %s, double %s, double %s", below.s, turned.s, x.s);
    }
    to->guess = 65536;
  }
  r->path[r->depth++] = w;
  for (uint32_t pc = l->head; w->set && pc < l->end; pc++) {
    if (!fast_inside(l, pc) || !fast_defines(l->f->code + pc) ||
        fast_at(l, pc, 0) != w) {
      continue;
    }
    FastReach more;
    if (!fast_reach_result(l, r, pc, &more)) {
      return 0;
    }
    fast_reach_add(l, r, to, &more, "fadd");
  }
  if (--r->depth <= to->open) {
    to->open = FAST_NONE; /* It only comes back to itself. */
  }
  return 1;
}

/* Whether the result of PC is one whose size the loop can check beforehand. */
static int fast_limitable(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const FastWeb *d = fast_at(l, pc, 0);
  FastReaching r = {0};
  FastReach to;
  return op->op == ZX_OP_ARITH && op->args[1] <= 2 && d->defs == 1 && !d->entry &&
         fast_reach_result(l, &r, pc, &to) && to.guess <= fast_far;
}

/* Check the products before the loop starts. */
static void fast_limits(FastLoop *l) {
  for (uint32_t pc = l->head; pc < l->end && !l->leaf; pc++) {
    if (fast_makes_whole(l, pc) && fast_at(l, pc, 0)->limited) {
      FastReaching r = {.write = 1};
      FastReach to;
      if (!fast_reach_result(l, &r, pc, &to)) {
        zx_error("the native plan of a loop changed");
      }
      fast_check(l, fast_emit(l, "fcmp ole double %s, %s", to.text.s,
                              fast_literal(fast_far).s));
    }
  }
}
#endif
