#ifndef ZIRAN_NATIVE_FAST_INNER_H
#define ZIRAN_NATIVE_FAST_INNER_H

/* Inner loops that check their indexes once.
 *
 * In `for (let k = 0; k < n; k++) s += a[i * n + k]` the index moves by the same amount
 * at every turn: when the first and the last one lie inside the array, so do all of
 * them. Such a loop has its blocks twice. It looks at those two indexes when it starts,
 * and goes on without checks, or with a check at every turn as before. */

enum { INNER_LENGTH = 64, INNER_READS = 8, INNER_DEPTH = 12, INNER_FEW = 16 };

/* What a number is at a turn of the loop: always the same, the counter, the counter and
 * something that stays the same, or another multiple of it. */
enum { TURN_STAYS, TURN_COUNTER, TURN_BESIDE, TURN_MULTIPLE };

typedef struct {
  FastText text; /* An i64, which wraps around like the numbers it comes from. */
  int moves;
  int known; /* It is PLUS, after the counter if that is part of it. */
  double plus;
} FastTurn;

static int fast_within(const FastLoop *l, const FastInner *in, uint32_t pc) {
  return fast_inside(l, pc) && l->within[pc - l->head] == in - l->inners + 1;
}

/* How often loop IN assigns W, and where. */
static uint32_t fast_inner_sets(const FastLoop *l, const FastInner *in,
                                const FastWeb *w, uint32_t *where) {
  uint32_t count = 0;
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    if (fast_within(l, in, pc) && fast_defines(l->f->code + pc) &&
        fast_at(l, pc, 0) == w) {
      *where = pc;
      count++;
    }
  }
  return count;
}

/* Whether PC reads the length of an array that stays the same in IN. */
static int fast_same_length(const FastLoop *l, const FastInner *in, uint32_t pc) {
  uint32_t text = l->f->code[pc].op == ZX_OP_GET ? fast_text(l, pc, 2) : 0, where;
  return text && fast_names(l, text, "length") &&
         !fast_inner_sets(l, in, fast_at(l, pc, 1), &where);
}

static int fast_turn(FastLoop *l, const FastInner *in, uint32_t pc, uint32_t k,
                     const char *at, uint32_t depth, FastTurn *to);

/* What the copy, sum, difference or product at PC gives, see fast_turn(). */
static int fast_turn_of(FastLoop *l, const FastInner *in, uint32_t pc, const char *at,
                        uint32_t depth, FastTurn *to) {
  static const char *const way[] = {"add", "sub", "mul"};
  const ZxInstruction *op = l->f->code + pc;
  uint32_t first, last, k = op->args[1];
  FastTurn x, y;
  if (fast_copies(l, op, &first, &last)) {
    return first == last && !fast_source(l, op) &&
           fast_turn(l, in, pc, first, at, depth, to);
  }
  if (op->op != ZX_OP_ARITH || k > 2 || !fast_turn(l, in, pc, 2, at, depth, &x) ||
      !fast_turn(l, in, pc, 3, at, depth, &y) || (k == 2 && x.moves && y.moves)) {
    return 0;
  }
  *to = (FastTurn){.moves = TURN_STAYS};
  if (x.moves || y.moves) {
    int beside = k < 2 && x.moves < TURN_MULTIPLE && !y.moves;
    beside |= !k && y.moves < TURN_MULTIPLE && !x.moves;
    to->moves = beside ? TURN_BESIDE : TURN_MULTIPLE;
  }
  if (k < 2 && x.known && y.known) {
    to->plus = k ? x.plus - y.plus : x.plus + y.plus;
    to->known = fabs(to->plus) <= fast_far;
  }
  if (at) {
    to->text = fast_emit(l, "%s i64 %s, %s", way[k], x.text.s, y.text.s);
  }
  return 1;
}

/* What operand K of PC is at the turn of loop IN that starts with the counter AT.
 * Without AT it only finds out whether that can be told. */
static int fast_turn(FastLoop *l, const FastInner *in, uint32_t pc, uint32_t k,
                     const char *at, uint32_t depth, FastTurn *to) {
  double c;
  *to = (FastTurn){.moves = TURN_STAYS};
  if (fast_constant(l, pc, k, &c)) {
    if (!(fabs(c) <= fast_exact) || trunc(c) != c) {
      return 0;
    }
    to->text = fast_text_of("%" PRId64, (int64_t)c);
    to->known = 1;
    to->plus = c;
    return 1;
  }
  const FastWeb *w = fast_at(l, pc, k);
  if (w == in->counter) {
    to->text = fast_text_of("%s", at ? at : "");
    to->moves = TURN_COUNTER;
    to->known = 1;
    return pc <= in->step; /* Behind that it is the next turn's. */
  }
  uint32_t where = 0, count = fast_inner_sets(l, in, w, &where);
  if (!count && fast_whole_class(w)) {
    if (at) {
      to->text = fast_load(l, w, w->cls == FAST_INT ? "i32" : "i64");
      if (w->cls == FAST_INT) {
        to->text = fast_emit(l, "sext i32 %s to i64", to->text.s);
      }
    }
    return 1;
  }
  if (count != 1 || w->defs != 1 || w->entry || !depth) {
    return 0;
  }
  if (fast_same_length(l, in, where)) {
    if (at) {
      to->text = fast_emit(l, "load i64, ptr %%length%u",
                           fast_number(l, fast_at(l, where, 1)));
    }
    return 1;
  }
  return fast_whole_class(w) && fast_turn_of(l, in, where, at, depth - 1, to);
}

/* What operand K of PC is as a double, if it is the same at every turn of loop IN. */
static int fast_still(FastLoop *l, const FastInner *in, uint32_t pc, uint32_t k,
                      int write, uint32_t depth, FastText *to) {
  static const char *const way[] = {"fadd", "fsub", "fmul", "fdiv"};
  double c;
  if (fast_constant(l, pc, k, &c)) {
    *to = fast_literal(c);
    return 1;
  }
  const FastWeb *w = fast_at(l, pc, k);
  uint32_t where = 0, count = fast_inner_sets(l, in, w, &where), first, last;
  if (!count && fast_whole_class(w)) {
    if (write) {
      const char *type = w->cls == FAST_INT ? "i32" : "i64";
      *to = fast_emit(l, "sitofp %s %s to double", type, fast_load(l, w, type).s);
    }
    return 1;
  }
  if (!count && w->cls == FAST_NUMBER) {
    if (write) {
      *to = fast_load(l, w, "double");
    }
    return 1;
  }
  if (count != 1 || w->defs != 1 || w->entry || !depth ||
      (w->cls != FAST_NUMBER && !fast_whole_class(w))) {
    return 0;
  }
  const ZxInstruction *op = l->f->code + where;
  if (fast_copies(l, op, &first, &last)) {
    return first == last && !fast_source(l, op) &&
           fast_still(l, in, where, first, write, depth - 1, to);
  }
  FastText x, y;
  if (op->op != ZX_OP_ARITH || op->args[1] > 3 ||
      !fast_still(l, in, where, 2, write, depth - 1, &x) ||
      !fast_still(l, in, where, 3, write, depth - 1, &y)) {
    return 0;
  }
  if (write) {
    *to = fast_emit(l, "%s double %s, %s", way[op->args[1]], x.s, y.s);
  }
  return 1;
}

/* The blocks of the loop that goes back to HEAD, if it holds no other one, is only
 * entered at HEAD, and leaves every array as long as it is. The functions that a loop
 * can call do so, too. */
static int fast_inner_blocks(FastLoop *l, FastInner *in) {
  unsigned char own = (unsigned char)(in - l->inners + 1);
  uint32_t head = in->head, next[2], size = 0;
  for (int again = 1, first = 1; again; first = 0) {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
      if (!fast_inside(l, pc) || l->within[pc - l->head] == own) {
        continue;
      }
      uint32_t end = fast_block_end(l, pc);
      for (uint32_t n = fast_targets(l->f, end, next); n--;) {
        int back = next[n] == head && pc >= head;
        if (back || (!first && next[n] != head && fast_within(l, in, next[n]))) {
          memset(l->within + (pc - l->head), own, end - pc);
          again = 1;
        }
      }
    }
  }
  if (!fast_within(l, in, head) || (head != l->head && fast_within(l, in, l->head))) {
    return 0;
  }
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    if (!fast_within(l, in, pc)) {
      continue;
    }
    if (pc < head || ++size > INNER_LENGTH || fast_list_method(l, pc)) {
      return 0;
    }
    if (fast_block_end(l, pc) == pc + 1) {
      for (uint32_t n = fast_targets(l->f, pc + 1, next); n--;) {
        if (next[n] <= pc && next[n] != head && fast_within(l, in, next[n])) {
          return 0;
        }
      }
    }
  }
  return 1;
}

/* Find the counter: a number that takes the same step at every turn, and that the loop
 * compares, before it does anything else, with one that stays the same. */
static int fast_inner_counter(FastLoop *l, FastInner *in) {
  uint32_t end = fast_block_end(l, in->head), at = fast_decides(l, end - 1), where;
  const ZxInstruction *last = l->f->code + end - 1;
  if (last->op != ZX_OP_BRANCH || at == end - 1) {
    return 0;
  }
  int stays = fast_within(l, in, end); /* When the comparison holds. */
  if (stays == fast_within(l, in, last->args[1])) {
    return 0;
  }
  for (uint32_t pc = in->head; pc < l->end; pc++) {
    if (!fast_within(l, in, pc) || !fast_defines(l->f->code + pc)) {
      continue;
    }
    FastTurn x;
    in->counter = fast_at(l, pc, 0);
    in->step = pc;
    if (!fast_whole_class(in->counter) ||
        (in->counter->defs == 1 && !in->counter->entry) ||
        fast_inner_sets(l, in, in->counter, &where) != 1 ||
        !fast_turn_of(l, in, pc, NULL, INNER_DEPTH, &x) || x.moves != TURN_BESIDE ||
        !x.known || !x.plus || fabs(x.plus) > 65536) {
      continue;
    }
    in->by = (int64_t)x.plus;
    for (uint32_t k = 2; k <= 3; k++) {
      int relation = (int)l->f->code[at].args[1] - 8;
      relation = k == 2 ? relation : relation ^ 2;
      relation = stays ? relation : 3 - relation;
      if ((relation < 2) != (in->by > 0) ||
          !fast_turn(l, in, at, k, NULL, INNER_DEPTH, &x) ||
          (x.moves != TURN_COUNTER && x.moves != TURN_BESIDE)) {
        continue;
      }
      FastText other;
      in->whole = fast_turn(l, in, at, 5 - k, NULL, INNER_DEPTH, &x);
      if (in->whole ? x.moves != TURN_STAYS
                    : !stays || !fast_still(l, in, at, 5 - k, 0, INNER_DEPTH, &other)) {
        continue;
      }
      double c;
      if (in->by > 0 && fast_constant(l, at, 5 - k, &c) && c <= INNER_FEW) {
        continue; /* Most likely it only has a few turns. */
      }
      in->at = at;
      in->side = k;
      in->relation = relation;
      return 1;
    }
  }
  return 0;
}

/* Find the inner loops, and the indexes that they can check when they start. */
static void fast_inner(FastLoop *l) {
  uint32_t next[2], where, length = l->end - l->head;
  unsigned char *before = calloc(length, 1);
  l->within = calloc(length, 1);
  l->bounded = calloc(length, 1);
  if (!before || !l->within || !l->bounded) {
    zx_error("out of memory");
  }
  for (uint32_t pc = l->head; pc < l->end && l->inner_count < FAST_INNERS;
       pc = fast_block_end(l, pc)) {
    uint32_t end = fast_block_end(l, pc), reads = 0;
    for (uint32_t n = fast_inside(l, pc) ? fast_targets(l->f, end, next) : 0; n--;) {
      if (next[n] > pc || !fast_inside(l, next[n]) || l->within[next[n] - l->head]) {
        continue;
      }
      FastInner *in = l->inners + l->inner_count;
      *in = (FastInner){.head = next[n]};
      int able = fast_inner_blocks(l, in) && fast_inner_counter(l, in);
      for (uint32_t at = fast_block_end(l, in->head); able && at < l->end; at++) {
        const ZxInstruction *op = l->f->code + at;
        int read = op->op == ZX_OP_GET;
        FastTurn x;
        if (fast_within(l, in, at) && (read || op->op == ZX_OP_SET) &&
            !fast_text(l, at, read ? 2 : 1) && reads < INNER_READS &&
            !fast_inner_sets(l, in, fast_at(l, at, read), &where) &&
            fast_turn(l, in, at, read ? 2 : 1, NULL, INNER_DEPTH, &x)) {
          l->bounded[at - l->head] = (unsigned char)(l->inner_count + 1);
          reads++;
        }
      }
      if (reads) {
        memcpy(before, l->within, length);
        l->inner_count++;
        break;
      }
      memcpy(l->within, before, length);
    }
  }
  free(before);
}

/* The last number on this side of the one that the counter is compared with. */
static FastText fast_inner_end(FastLoop *l, const FastInner *in) {
  FastTurn to;
  if (in->whole) {
    fast_turn(l, in, in->at, 5 - in->side, "0", INNER_DEPTH, &to);
    return in->relation % 2
               ? to.text
               : fast_emit(l, "add i64 %s, %d", to.text.s, in->relation == 0 ? -1 : 1);
  }
  FastText x;
  fast_still(l, in, in->at, 5 - in->side, 1, INNER_DEPTH, &x);
  FastText i = fast_emit(l, "call i64 @llvm.fptosi.sat.i64.f64(double %s)", x.s);
  FastText back = fast_emit(l, "sitofp i64 %s to double", i.s);
  int below = in->relation == 0 || in->relation == 3;
  /* It lies on the other side of what is left without the part behind the point. */
  back = fast_emit(l, "fcmp %s double %s, %s", below ? "olt" : "ogt", back.s, x.s);
  back = fast_emit(l, "zext i1 %s to i64", back.s);
  i = fast_emit(l, "%s i64 %s, %s", below ? "add" : "sub", i.s, back.s);
  return in->relation % 2
             ? i
             : fast_emit(l, "add i64 %s, %d", i.s, in->relation == 0 ? -1 : 1);
}

/* Look at the first and the last index of everything that loop IN reads or writes, and
 * choose between its two versions. All of this wraps around: an index that the loop
 * gets to is the same number modulo 2^64, and lies between those two. */
static void fast_inner_start(FastLoop *l, const FastInner *in) {
  FastTurn x, y;
  FastText first =
      fast_load(l, in->counter, in->counter->cls == FAST_INT ? "i32" : "i64");
  if (in->counter->cls == FAST_INT) {
    first = fast_emit(l, "sext i32 %s to i64", first.s);
  }
  FastText next = fast_emit(l, "add i64 %s, %" PRId64, first.s, in->by);
  fast_turn(l, in, in->at, in->side, first.s, INNER_DEPTH, &x);
  FastText end = fast_inner_end(l, in);
  FastText turns = in->by > 0 ? fast_emit(l, "sub i64 %s, %s", end.s, x.text.s)
                              : fast_emit(l, "sub i64 %s, %s", x.text.s, end.s);
  FastText all = fast_emit(l, "icmp ult i64 %s, %" PRId64, turns.s, INT64_C(1) << 31);
  int64_t by = in->by > 0 ? in->by : -in->by;
  turns = by > 1 ? fast_emit(l, "udiv i64 %s, %" PRId64, turns.s, by) : turns;
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    if (l->bounded[pc - l->head] != in - l->inners + 1) {
      continue;
    }
    int read = l->f->code[pc].op == ZX_OP_GET;
    uint32_t key = read ? 2 : 1;
    fast_turn(l, in, pc, key, first.s, INNER_DEPTH, &x);
    FastText n =
        fast_emit(l, "load i64, ptr %%length%u", fast_number(l, fast_at(l, pc, read)));
    FastText ok = fast_emit(l, "icmp ult i64 %s, %s", x.text.s, n.s);
    all = fast_emit(l, "and i1 %s, %s", all.s, ok.s);
    if (x.moves == TURN_STAYS) {
      continue;
    }
    fast_turn(l, in, pc, key, next.s, INNER_DEPTH, &y);
    FastText step = fast_emit(l, "sub i64 %s, %s", y.text.s, x.text.s);
    ok = fast_emit(l, "add i64 %s, %" PRId64, step.s, INT64_C(1) << 30);
    ok = fast_emit(l, "icmp ult i64 %s, %" PRId64, ok.s, INT64_C(1) << 31);
    all = fast_emit(l, "and i1 %s, %s", all.s, ok.s);
    step = fast_emit(l, "mul i64 %s, %s", step.s, turns.s);
    step = fast_emit(l, "add i64 %s, %s", x.text.s, step.s);
    ok = fast_emit(l, "icmp ult i64 %s, %s", step.s, n.s);
    all = fast_emit(l, "and i1 %s, %s", all.s, ok.s);
  }
  FastText checked = fast_block_name(l, in->head, 0);
  fprintf(l->out, "  br i1 %s, label %%%s, label %%%s, !prof !8\n", all.s,
          fast_block_name(l, in->head, 1).s, checked.s);
}
#endif
