#ifndef ZIRAN_NATIVE_FAST_RANGES_H
#define ZIRAN_NATIVE_FAST_RANGES_H

/* Between which numbers the integers of a fast loop lie. What a comparison has found
 * out holds until one of its sides changes: after `i < n` the next `i + 1` can't leave
 * the 32 bits that `n` fits in, so it needs no check. */

static const double fast_exact = 9007199254740991.0;
/* What a checked product may reach, so that sums and small multiples stay exact. */
static const double fast_far = 1125899906842624.0;

/* As far as an integer in 32 bits or in 64 can go for sums to be exact. */
static double fast_nearest(int wide) {
  return wide ? 4503599627370496.0 : INT32_MAX;
}

static double fast_literal_of(const ZxInstruction *op) {
  uint64_t bits = ((uint64_t)op->args[2] << 32) | op->args[1];
  double c;
  memcpy(&c, &bits, sizeof c);
  return c;
}

/* Whether a number constant is an integer of 32 bits. */
static int fast_whole_number(const ZxInstruction *op) {
  double c = fast_literal_of(op);
  return c >= INT32_MIN && c <= INT32_MAX && trunc(c) == c && !(!c && signbit(c));
}

/* Whether the loop compares an integer with a number of its own that never changes,
 * and leaves where the integer reaches fast_nearest(). See fast_bound(). */
static int fast_near(const FastLoop *l, uint32_t pc) {
  const uint32_t *a = l->f->code[pc].args;
  int left = fast_integral(l, pc, 2);
  if (a[1] < 8 || left == fast_integral(l, pc, 3)) {
    return 0;
  }
  const FastWeb *x = fast_at(l, pc, left ? 2 : 3);
  const FastWeb *b = fast_origin(l, fast_at(l, pc, left ? 3 : 2));
  return fast_whole_class(x) && !b->set && b->cls == FAST_NUMBER &&
         (left ? a[1] <= 9 : a[1] >= 10);
}

/* The bits of KNOWN for comparison N: for each operand, whether the comparison was
 * true, and then the same for false. */
enum { FAST_FACTS = 4 };

/* Whether register R seems to start the loop with a number from 0 on: what comes right
 * before the loop gives it one. The loop can also be entered in the middle, after what
 * only the slow form can do, so it has to check. */
static int fast_natural(const FastLoop *l, uint32_t r) {
  const ZxFunction *f = l->f;
  uint32_t pc = l->head, at = 0;
  if (r >= f->registers) {
    return 0;
  }
  while (!at && pc && l->flow->block[pc - 1] == l->flow->block[l->head - 1]) {
    const ZxInstruction *op = f->code + --pc;
    if (!op->count || !(copy_operand(op, 0) & OPERAND_WRITES) || op->args[0] != r) {
      continue;
    }
    if (op->op == ZX_OP_MOVE) {
      r = op->args[1];
    } else if (op->op == ZX_OP_NUMBER) {
      at = pc + 1;
    } else {
      return 0;
    }
  }
  at = at ? at : l->outer[r];
  if (!at) {
    return 0;
  }
  return !(f->code[at - 1].args[2] >> 31) && fast_whole_number(f->code + at - 1);
}

/* The comparison that decides at the branch at PC, or PC. */
static uint32_t fast_decides(const FastLoop *l, uint32_t pc) {
  uint32_t at = pc, k = 0;
  for (;;) {
    uint32_t def = fast_operand(l, at, k);
    if (def <= l->registers || def - l->registers - 1 + l->head >= at) {
      return pc;
    }
    at = def - l->registers - 1 + l->head;
    if (l->flow->block[at] != l->flow->block[pc]) {
      return pc;
    }
    if (l->f->code[at].op != ZX_OP_TYPED_UNBOX) {
      break;
    }
    k = 2; /* It is a boolean, or the loop has left. */
  }
  const ZxInstruction *op = l->f->code + at;
  return op->op == ZX_OP_ARITH && op->args[1] >= 8 && op->args[1] <= 11 ? at : pc;
}

/* The variable to remember for operand K of the comparison at AT, which decides at PC
 * where to go: in `i = next; if (next < n)` it is I that is used from there on. */
static const FastWeb *fast_compared(const FastLoop *l, uint32_t at, uint32_t k,
                                    uint32_t pc) {
  const FastWeb *side = fast_at(l, at, k), *copy = side;
  uint32_t start = at;
  while (start > l->head && l->flow->block[start - 1] == l->flow->block[at]) {
    start--;
  }
  for (uint32_t i = start; i < pc; i++) {
    const ZxInstruction *op = l->f->code + i;
    const FastWeb *d = fast_defines(op) ? fast_at(l, i, 0) : NULL;
    if (d && i < at && op->op == ZX_OP_MOVE && fast_at(l, i, 1) == side) {
      copy = d;
    } else if (d && (d == side || d == copy)) {
      copy = side;
    }
  }
  return copy;
}

/* Find the comparisons that decide where the loop goes, and by position what they have
 * found out about operands that still have the same value. */
static void fast_guards(FastLoop *l) {
  const CopyFlow *flow = l->flow;
  uint32_t length = l->end - l->head, next[2];
  uint32_t branch[FAST_GUARDS];
  for (uint32_t pc = l->head; pc < l->end && l->guard_count < FAST_GUARDS; pc++) {
    const ZxInstruction *op = l->f->code + pc;
    uint32_t at =
        op->op == ZX_OP_BRANCH && fast_inside(l, pc) ? fast_decides(l, pc) : pc;
    if (at == pc) {
      continue;
    }
    int same = 1;
    for (uint32_t i = at + 1; i < pc; i++) {
      same &= !fast_defines(l->f->code + i) || (fast_at(l, i, 0) != fast_at(l, at, 2) &&
                                                fast_at(l, i, 0) != fast_at(l, at, 3));
    }
    if (same) {
      branch[l->guard_count] = pc;
      l->sides[l->guard_count][0] = fast_compared(l, at, 2, pc);
      l->sides[l->guard_count][1] = fast_compared(l, at, 3, pc);
      l->guards[l->guard_count++] = at;
    }
  }
  if (!l->guard_count) {
    return;
  }
  uint64_t *entry = malloc(flow->count * sizeof *entry);
  l->known = calloc(length, sizeof *l->known);
  if (!entry || !l->known) {
    zx_error("out of memory");
  }
  for (uint32_t b = 0; b < flow->count; b++) {
    entry[b] = b == flow->block[l->head] ? 0 : UINT64_MAX;
  }
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
      if (!fast_inside(l, pc)) {
        continue;
      }
      uint32_t end = fast_block_end(l, pc);
      uint64_t now = entry[flow->block[pc]];
      for (uint32_t i = pc; i < end; i++) {
        l->known[i - l->head] = now;
        if (!fast_defines(l->f->code + i)) {
          continue;
        }
        const FastWeb *d = fast_at(l, i, 0);
        for (uint32_t n = 0; n < l->guard_count; n++) {
          for (uint32_t k = 0; k < 2; k++) {
            if (l->sides[n][k] == d) {
              now &= ~(UINT64_C(5) << (n * FAST_FACTS + k));
            }
          }
        }
      }
      uint32_t targets = fast_targets(l->f, end, next);
      for (uint32_t t = 0; t < targets; t++) {
        if (!fast_inside(l, next[t])) {
          continue;
        }
        uint64_t then = now;
        for (uint32_t n = 0; n < l->guard_count; n++) {
          if (branch[n] == end - 1 && l->f->code[end - 1].args[1] != end) {
            then &= ~(UINT64_C(15) << n * FAST_FACTS);
            then |= UINT64_C(3) << (n * FAST_FACTS + (next[t] == end ? 0 : 2));
          }
        }
        uint64_t *to = entry + flow->block[next[t]];
        again |= (*to & then) != *to;
        *to &= then;
      }
    }
  }
  free(entry);
}

/* What fact N of KNOWN says about web W: its relation to the other operand of the
 * comparison, whose number is OTHER, or -1 if it is about something else. The relations
 * are <, <=, > and >=. */
static int fast_fact(const FastLoop *l, uint32_t n, const FastWeb *w, uint32_t *other) {
  uint32_t at = l->guards[n / FAST_FACTS], k = n % 2;
  if (l->sides[n / FAST_FACTS][k] != w) {
    return -1;
  }
  int relation = (int)l->f->code[at].args[1] - 8;
  relation = n % FAST_FACTS < 2 ? relation : 3 - relation;
  *other = 3 - k;
  return k ? relation ^ 2 : relation;
}

/* Between which numbers operand K of PC lies there. */
static void fast_side(const FastLoop *l, uint32_t pc, uint32_t k, double *low,
                      double *high) {
  const FastWeb *w = fast_at(l, pc, k);
  double c;
  *low = w->low;
  *high = w->high;
  if (fast_constant(l, pc, k, &c)) {
    *low = *high = c;
    return;
  }
  uint64_t known = l->known ? l->known[pc - l->head] : 0;
  for (uint32_t n = 0; known; n++, known >>= 1) {
    uint32_t other;
    int relation = known & 1 ? fast_fact(l, n, w, &other) : -1;
    if (relation < 0) {
      continue;
    }
    uint32_t at = l->guards[n / FAST_FACTS];
    const FastWeb *o = fast_at(l, at, other);
    double least = o->low, most = o->high;
    if (fast_constant(l, at, other, &c)) {
      if (isnan(c)) {
        continue;
      }
      least = most = c;
    } else if (!fast_whole_class(o)) {
      if (n % FAST_FACTS >= 2 || relation > 1 || !fast_near(l, at)) {
        continue;
      }
      relation = 0;
      most = fast_nearest(l->beyond >> n / FAST_FACTS & 1);
    }
    switch (relation) {
    case 0:
      *high = fmin(*high, ceil(most) - 1);
      break;
    case 1:
      *high = fmin(*high, floor(most));
      break;
    case 2:
      *low = fmax(*low, floor(least) + 1);
      break;
    case 3:
      *low = fmax(*low, ceil(least));
      break;
    }
  }
}

/* Between which numbers a sum, a difference or a product lies. */
static void fast_result(const FastLoop *l, uint32_t pc, double *low, double *high) {
  double x[2], y[2];
  uint32_t way = l->f->code[pc].args[1];
  fast_side(l, pc, 2, x, x + 1);
  fast_side(l, pc, 3, y, y + 1);
  if (!(x[0] <= x[1] && y[0] <= y[1])) {
    *low = HUGE_VAL;
    *high = -HUGE_VAL;
    return;
  }
  if (way == 2) {
    double p[] = {x[0] * y[0], x[0] * y[1], x[1] * y[0], x[1] * y[1]};
    *low = fmin(fmin(p[0], p[1]), fmin(p[2], p[3]));
    *high = fmax(fmax(p[0], p[1]), fmax(p[2], p[3]));
  } else {
    *low = way ? x[0] - y[1] : x[0] + y[0];
    *high = way ? x[1] - y[0] : x[1] + y[1];
  }
  if (fast_at(l, pc, 0)->limited) {
    *low = fmax(*low, -fast_far);
    *high = fmin(*high, fast_far);
  }
}

/* Whether the operation can work with integers alone, and between which its
 * result then lies, or nowhere (LOW > HIGH) if it can't be reached. Reads from memory
 * are taken for integers where a reader needs one, and checked. */
static int fast_whole(FastLoop *l, uint32_t pc, double *low, double *high) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  double c;
  uint32_t first, last;
  *low = INT32_MIN;
  *high = INT32_MAX;
  if (fast_copies(l, op, &first, &last)) {
    double least, most;
    fast_side(l, pc, first, low, high);
    fast_side(l, pc, last, &least, &most);
    *low = fmin(*low, least);
    *high = fmax(*high, most);
    return fast_whole_class(fast_at(l, pc, first)) &&
           fast_whole_class(fast_at(l, pc, last));
  }
  switch (op->op) {
  case ZX_OP_NUMBER:
    *low = *high = fast_literal_of(op);
    return fast_whole_number(op);
  case ZX_OP_GET:
    *low = fast_at(l, pc, 0)->counts ? 0 : INT32_MIN;
    return 1;
  case ZX_OP_LOCAL_GET:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
    return 1;
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    return !fast_call_writes(l, pc);
  case ZX_OP_TYPED: {
    uint32_t from = fast_quotient(l, pc);
    if (from != FAST_NONE && fast_whole_class(fast_at(l, from, 2))) {
      fast_quotients(l, pc, from, low, high);
    }
    return a[2] != ZX01_SQRT;
  }
  case ZX_OP_TYPED_CONVERT:
    if (fast_widens(op) && a[1] == 4) {
      *low = 0;
      *high = UINT32_MAX;
    }
    return fast_widens(op);
  case ZX_OP_I32:
    if (a[1] == ZX01_CONVERT && a[2] == 4) {
      *low = 0;
      *high = UINT32_MAX;
    }
    return a[1] == ZX01_CONVERT;
  case ZX_OP_UNARY: {
    double least, most;
    fast_side(l, pc, 2, &least, &most);
    if (a[1] == 1) {
      *low = -most;
      *high = -least;
    }
    return a[1] == 3 || fast_whole_class(fast_at(l, pc, 2));
  }
  case ZX_OP_ARITH: {
    double x[2], y[2];
    int whole =
        fast_whole_class(fast_at(l, pc, 2)) && fast_whole_class(fast_at(l, pc, 3));
    if (a[1] <= 2) {
      if (whole) {
        fast_result(l, pc, low, high);
      }
      return whole;
    }
    fast_side(l, pc, 2, x, x + 1);
    fast_side(l, pc, 3, y, y + 1);
    switch (a[1]) {
    case 3: {
      /* What a reader with 32 bits needs of it, or all if nothing is left over. */
      unsigned wants = fast_at(l, pc, 0)->wants;
      c = fast_divides(l, pc);
      *low = trunc(x[0] / c);
      *high = trunc(x[1] / c);
      return whole && c && (wants & WANTS_EXACT || !(wants & WANTS_REST));
    }
    case 4: {
      double most = fmax(fabs(y[0]), fabs(y[1])) - 1;
      *low = x[0] < 0 ? fmax(-most, x[0]) : 0;
      *high = x[1] > 0 ? fmin(most, x[1]) : 0;
      return whole && most >= 0;
    }
    case 12:
      for (uint32_t k = 2; k <= 3; k++) {
        if (fast_constant(l, pc, k, &c) && c >= 0 && c <= INT32_MAX && trunc(c) == c) {
          *low = 0;
          *high = c;
        }
      }
      return 1;
    case 17:
      *low = 0;
      *high = UINT32_MAX;
      if (fast_constant(l, pc, 3, &c) && c >= 0 && c <= 31 && trunc(c) == c) {
        *high = (double)(UINT32_MAX >> (unsigned)c);
      }
      return 1;
    }
    return a[1] >= 12;
  }
  }
  return 0;
}

static int fast_makes_whole(const FastLoop *l, uint32_t pc) {
  return fast_inside(l, pc) && fast_defines(l->f->code + pc) &&
         fast_whole_class(fast_at(l, pc, 0));
}

/* The least that a variable starts with, or gets from an operation that is checked. */
static double fast_least(const FastWeb *w) {
  return w->natural && !w->fixed ? 0 : INT32_MIN;
}

/* The next number from X on, away from 0, where a range that keeps growing rests. */
static double fast_rest(double x) {
  static const double rests[] = {0, 65536, 16777216, 2147483647};
  double size = x < 0 ? -x - 1 : x;
  for (uint32_t i = 0; i < sizeof rests / sizeof *rests; i++) {
    if (size <= rests[i]) {
      return x < 0 ? -rests[i] - 1 : rests[i];
    }
  }
  return x < 0 ? fmin(x, -fast_exact) : fmax(x, fast_exact);
}

/* Find the ranges of all integers, from what they start with to what they can become.
 * Stops at one that goes beyond what integers can do, and marks it: such a result is
 * checked and then lies within 32 bits. The caller starts again, or has no more
 * patience (LAST). */
static int fast_settle(FastLoop *l, uint32_t count, int last) {
  double low, high;
  for (uint32_t i = 0; i < count; i++) {
    FastWeb *w = l->webs + i;
    if (fast_whole_class(w)) {
      int some = w->entry || w->fixed;
      w->low = some ? fast_least(w) : HUGE_VAL;
      w->high = some ? INT32_MAX : -HUGE_VAL;
    }
  }
  for (uint32_t pass = 0, again = 1; again; pass++) {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      FastWeb *d = fast_makes_whole(l, pc) ? fast_at(l, pc, 0) : NULL;
      if (!d || d->fixed) {
        continue;
      }
      int ready = 1;
      for (uint32_t k = 1; k < l->f->code[pc].count; k++) {
        if (copy_operand(l->f->code + pc, k) & OPERAND_READS) {
          const FastWeb *w = fast_at(l, pc, k);
          ready &= !fast_whole_class(w) || w->low <= w->high;
        }
      }
      if (!ready || (fast_whole(l, pc, &low, &high), !(low <= high)) ||
          (low >= d->low && high <= d->high)) {
        continue;
      }
      again = 1;
      if (low < d->low) {
        d->low = pass < 3 ? low : fast_rest(fmin(low, 0));
      }
      if (high > d->high) {
        d->high = pass < 3 ? high : fast_rest(fmax(high, 0));
      }
      if (d->low < -fast_exact || d->high > fast_exact ||
          (d->entry && (d->low < INT32_MIN || d->high > INT32_MAX))) {
        d->fixed = 1;
        d->low = INT32_MIN;
        d->high = INT32_MAX;
        if (!last) {
          return 0;
        }
      }
    }
  }
  return 1;
}

/* What is inside the ranges found stays inside them, so a second look can only make
 * them smaller. */
static void fast_tighten(FastLoop *l, uint32_t count) {
  double low, high, *range = malloc(2 * (size_t)count * sizeof *range);
  if (!range) {
    zx_error("out of memory");
  }
  for (int turn = 0; turn < 2; turn++) {
    for (uint32_t i = 0; i < count; i++) {
      int some = l->webs[i].entry || l->webs[i].fixed;
      range[2 * i] = some ? fast_least(l->webs + i) : HUGE_VAL;
      range[2 * i + 1] = some ? INT32_MAX : -HUGE_VAL;
    }
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      if (fast_makes_whole(l, pc) && !fast_at(l, pc, 0)->fixed) {
        fast_whole(l, pc, &low, &high);
        double *r = range + 2 * (fast_at(l, pc, 0) - l->webs);
        if (low <= high) {
          r[0] = fmin(r[0], low);
          r[1] = fmax(r[1], high);
        }
      }
    }
    for (uint32_t i = 0; i < count; i++) {
      FastWeb *w = l->webs + i;
      if (fast_whole_class(w) && range[2 * i] <= range[2 * i + 1]) {
        w->low = fmax(w->low, range[2 * i]);
        w->high = fmin(w->high, range[2 * i + 1]);
      }
    }
  }
  for (uint32_t i = 0; i < count; i++) {
    FastWeb *w = l->webs + i;
    if (fast_whole_class(w) && !(w->low <= w->high)) {
      w->low = INT32_MIN; /* Nothing ever gives it a value. */
      w->high = INT32_MAX;
    }
  }
  free(range);
}

/* Find the ranges and make them agree with how the loop compares. */
static void fast_find_ranges(FastLoop *l, uint32_t count) {
  for (uint32_t tries = 0;; tries++) {
    if (!fast_settle(l, count, tries >= FAST_GUARDS * 2)) {
      continue;
    }
    uint64_t beyond = l->beyond;
    for (uint32_t n = 0; n < l->guard_count; n++) {
      uint32_t at = l->guards[n];
      if (fast_near(l, at)) {
        const FastWeb *x = fast_at(l, at, fast_integral(l, at, 2) ? 2 : 3);
        if (x->low < INT32_MIN || x->high > INT32_MAX) {
          l->beyond |= UINT64_C(1) << n;
        }
      }
    }
    if (beyond == l->beyond) {
      return;
    }
  }
}

/* Demote what can't be an integer, then see which need no more than 32 bits
 * and which stay exact in 64 without a check. */
static void fast_integers(FastLoop *l, uint32_t count) {
  double low, high;
  int some = 0;
  for (uint32_t r = 0; r < l->registers; r++) {
    FastWeb *w = fast_web(l, r + 1);
    if (l->outer[r] && fast_whole_class(w) &&
        !fast_whole_number(l->f->code + l->outer[r] - 1)) {
      w->cls = FAST_NUMBER;
    }
  }
  do {
    l->changed = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      if (fast_makes_whole(l, pc)) {
        FastWeb *d = fast_at(l, pc, 0);
        some = 1;
        if (!fast_whole(l, pc, &low, &high)) {
          d->cls = FAST_NUMBER;
          l->changed = 1;
        }
      }
    }
  } while (l->changed);
  if (!some) {
    return;
  }
  for (uint32_t r = 0; r < l->registers && !l->leaf; r++) {
    FastWeb *w = fast_web(l, r + 1);
    w->natural = w->entry && w->set && fast_whole_class(w) && fast_natural(l, r);
  }
  if (!l->leaf) {
    fast_guards(l);
  }
  fast_find_ranges(l, count);
  /* Indexes such as `y * width + x` get by with one check for the whole loop. */
  for (uint32_t pc = l->head; pc < l->end && !l->leaf; pc++) {
    FastWeb *d = fast_makes_whole(l, pc) ? fast_at(l, pc, 0) : NULL;
    if (d && d->fixed && fast_limitable(l, pc)) {
      d->limited = 1;
      for (uint32_t i = 0; i < count; i++) {
        l->webs[i].fixed = 0; /* What uses it may get by without a check now. */
      }
      fast_find_ranges(l, count);
    }
  }
  for (int again = 1; again;) {
    again = 0;
    fast_tighten(l, count);
    for (uint32_t pc = l->head; pc < l->end && !l->leaf; pc++) {
      FastWeb *d = fast_makes_whole(l, pc) ? fast_at(l, pc, 0) : NULL;
      if (d && d->limited && !fast_limitable(l, pc)) {
        d->limited = 0;
        d->fixed = again = 1;
      }
    }
    if (again) {
      fast_find_ranges(l, count); /* The others may have counted on it. */
    }
  }
  for (uint32_t i = 0; i < count; i++) {
    FastWeb *w = l->webs + i;
    if (fast_whole_class(w)) {
      w->cls = w->low < INT32_MIN || w->high > INT32_MAX ? FAST_WIDE : FAST_INT;
    }
  }
}
#endif
