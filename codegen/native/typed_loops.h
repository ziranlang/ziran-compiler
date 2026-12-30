#ifndef ZIRAN_NATIVE_TYPED_LOOPS_H
#define ZIRAN_NATIVE_TYPED_LOOPS_H

/* Fast loops in a function that only knows numbers.
 *
 * TypeScript has one type for them, so a counter is a double here. A fast loop keeps
 * it as an integer while it is one. Its code is that of fast_loops.h: this file says
 * the operations in its words, and hands the variables over in a frame that exists
 * only for LLVM, which takes it apart after it has put the loop in place. */
struct TypedLoops {
  ZxFunction f;
  uint32_t *words;
  CopyFlow flow;
  ForwardedCode code;
  Emitter e;
  RegFact *facts;
  unsigned char *kinds; /* By block and register: its type there, or 0. */
  unsigned char *now;
  unsigned char *covered, *loop;
  FILE *functions;
  int used;
};

/* Say operation OP with the words of W where the loops have no form of their own. */
static ZxInstruction typed_word(const ZxInstruction *op, uint32_t w[5]) {
  static const unsigned char predicates[] = {6, 7, 0, 0, 0, 0,  0,
                                             0, 0, 0, 8, 9, 10, 11};
  const uint32_t *a = op->args;
  w[0] = a[0];
  if (op->op == ZX_OP_LINE || op->op == ZX_OP_CLEAR) {
    w[0] = w[1] = 0;
    return (ZxInstruction){ZX_OP_MOVE, 2, w};
  }
  if (op->op == ZX_OP_TYPED_CONST && (a[1] == ZX01_I32 || a[1] == ZX01_F64)) {
    double number = a[2];
    uint64_t bits = (uint64_t)a[2] | ((uint64_t)a[3] << 32);
    if (a[1] == ZX01_I32) {
      memcpy(&bits, &number, sizeof bits);
    }
    w[1] = (uint32_t)bits;
    w[2] = (uint32_t)(bits >> 32);
    return (ZxInstruction){ZX_OP_NUMBER, 3, w};
  }
  if (op->op == ZX_OP_TYPED_COMPARE && a[1] == ZX01_F64) {
    w[1] = predicates[a[2]];
    w[2] = a[3];
    w[3] = a[4];
    return (ZxInstruction){ZX_OP_ARITH, 4, w};
  }
  if ((op->op == ZX_OP_TYPED || op->op == ZX_OP_TYPED_COMPARE) && a[1] == ZX01_I32) {
    w[1] = op->op == ZX_OP_TYPED ? a[2] : ZX01_COMPARE;
    w[2] = op->op == ZX_OP_TYPED ? 0 : a[2];
    w[3] = a[3];
    w[4] = op->count > 4 ? a[4] : a[3];
    return (ZxInstruction){ZX_OP_I32, 5, w};
  }
  return *op;
}

/* Note in NOW the type that PC gives to a register. An operation without a result has
 * none: a store names a kind of memory where others name the register they write. */
static void typed_step(const ZxFunction *f, uint32_t pc, unsigned char *now) {
  const ZxInstruction *op = f->code + pc;
  unsigned char type = f->types[f->arity + 1 + pc];
  if (type && op->count && copy_operand(op, 0) & OPERAND_WRITES) {
    now[op->args[0]] = type;
  }
}

/* What each register holds at the start of each block. The reader has checked that
 * every way there agrees, so the first one tells. */
static void typed_kinds(TypedLoops *l) {
  const ZxFunction *f = &l->f;
  uint32_t count = 0, *work = malloc(l->flow.count * sizeof *work);
  unsigned char *seen = calloc(l->flow.count, 1), *now = malloc(f->registers);
  uint32_t *start = calloc(l->flow.count, sizeof *start);
  if (!work || !seen || !now || !start) {
    zx_error("out of memory");
  }
  for (uint32_t pc = f->length; pc--;) {
    start[l->flow.block[pc]] = pc;
  }
  seen[0] = 1;
  work[count++] = 0;
  while (count) {
    uint32_t b = work[--count], pc = start[b], next[2];
    memcpy(now, l->kinds + (size_t)b * f->registers, f->registers);
    do {
      typed_step(f, pc++, now);
    } while (pc < f->length && !l->flow.label[pc]);
    for (uint32_t n = fast_targets(f, pc, next); n--;) {
      uint32_t to = l->flow.block[next[n]];
      if (!seen[to]) {
        seen[to] = 1;
        memcpy(l->kinds + (size_t)to * f->registers, now, f->registers);
        work[count++] = to;
      }
    }
  }
  free(work);
  free(seen);
  free(now);
  free(start);
}

static void typed_loops_dispose(TypedLoops *l) {
  copy_flow_dispose(&l->flow);
  free(l->f.code);
  free(l->words);
  free(l->facts);
  free(l->kinds);
  free(l->now);
  free(l->covered);
  free(l->loop);
  free(l);
}

/* Write the fast loops to OUT, if any, and forget the rest. */
static int typed_loops_finish(TypedLoops *l, FILE *out) {
  if (!l) {
    return 0;
  }
  int used = l->used;
  size_t size;
  char *text = native_read_stream(l->functions, &size);
  if (out && used) {
    fwrite(text, 1, size, out);
  }
  free(text);
  typed_loops_dispose(l);
  return used;
}

/* The loops of F, or NULL where it has none that could get a fast form. */
static TypedLoops *typed_loops(const ZxFunction *f, uint32_t id,
                               const NativeCalls *calls) {
  int back = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    back |= (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) &&
            op->args[op->op == ZX_OP_BRANCH] <= pc;
  }
  if (!back || !calls || !calls->storage || calls->leaf || !f->registers) {
    return NULL;
  }
  TypedLoops *l = calloc(1, sizeof *l);
  if (!l) {
    zx_error("out of memory");
  }
  l->f = *f;
  l->f.code = malloc(f->length * sizeof *l->f.code);
  l->words = malloc(5 * (size_t)f->length * sizeof *l->words);
  l->facts = calloc(f->registers, sizeof *l->facts);
  l->covered = calloc(f->length, 1);
  l->loop = calloc(f->length, 1);
  if (!l->f.code || !l->words || !l->facts || !l->covered || !l->loop) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    l->f.code[pc] = typed_word(f->code + pc, l->words + 5 * (size_t)pc);
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t to = op->args[op->op == ZX_OP_BRANCH];
      l->loop[to] |= to <= pc;
    }
  }
  if (!copy_flow(&l->f, &l->flow) || l->flow.width > 32 ||
      (size_t)l->flow.count * f->registers > 1u << 20) {
    typed_loops_dispose(l);
    return NULL;
  }
  l->kinds = calloc((size_t)l->flow.count * f->registers, 1);
  l->now = calloc(f->registers, 1);
  l->functions = host_tmpfile();
  if (!l->kinds || !l->now || !l->functions) {
    zx_error("cannot create a temporary file");
  }
  typed_kinds(l);
  l->e = (Emitter){.calls = calls, .f = &l->f, .id = id, .facts = l->facts};
  return l;
}

/* Whether the fast loop keeps a number in an integer that the function has not. */
static int typed_gains(const FastLoop *l) {
  const ZxFunction *f = l->f;
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (fast_inside(l, pc) && op->count && copy_operand(op, 0) & OPERAND_WRITES &&
        !(op->op == ZX_OP_MOVE && op->args[0] == op->args[1]) &&
        op->op != ZX_OP_NUMBER && f->types[f->arity + 1 + pc] == ZX01_F64 &&
        fast_whole_class(fast_at(l, pc, 0))) {
      return 1;
    }
  }
  return 0;
}

/* Hand register R of type KIND over in the frame, or take it BACK. */
static void typed_frame(TypedEmitter *t, uint32_t r, unsigned kind, int back) {
  uint32_t place = typed_temp(t), number = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = getelementptr %%Value, ptr %%fast_frame, i32 %u, i32 1\n",
               place, r);
  if (back) {
    typed_printf(t->out, "  %%t%u = load double, ptr %%t%u\n", number, place);
  }
  if (!back) {
    uint32_t tag = typed_temp(t), v = typed_load(t, r, kind);
    if (kind == ZX01_F64) {
      number = v;
    } else {
      typed_printf(t->out, "  %%t%u = uitofp %s %%t%u to double\n", number,
                   typed_ir(kind), v);
    }
    typed_printf(t->out,
                 "  store double %%t%u, ptr %%t%u\n"
                 "  %%t%u = getelementptr %%Value, ptr %%fast_frame, i32 %u, i32 0\n"
                 "  store i32 %u, ptr %%t%u\n",
                 number, place, tag, r, kind == ZX01_BOOL ? ZX_BOOLEAN : ZX_NUMBER,
                 tag);
  } else if (kind == ZX01_F64) {
    typed_store(t, r, kind, number);
  } else {
    uint32_t v = typed_temp(t);
    typed_printf(t->out, "  %%t%u = %s double %%t%u%s\n", v,
                 kind == ZX01_BOOL ? "fcmp une" : "fptoui", number,
                 kind == ZX01_BOOL ? ", 0.0" : " to i32");
    typed_store(t, r, kind, v);
  }
}

static int typed_framed(unsigned kind) {
  return kind == ZX01_F64 || kind == ZX01_I32 || kind == ZX01_BOOL;
}

/* At the start of a loop's turn, let its fast form run. LABEL gets the places where
 * the function goes on. */
static void typed_loop(TypedLoops *t, TypedEmitter *e, uint32_t head,
                       unsigned char *label) {
  const ZxFunction *f = &t->f;
  TypedText *out = e->out;
  if (!t->loop[head] || t->covered[head]) {
    return;
  }
  const unsigned char *kinds = t->kinds + (size_t)t->flow.block[head] * f->registers;
  for (uint32_t r = 0; r < f->registers; r++) {
    t->facts[r] = (RegFact){.known = typed_framed(kinds[r]),
                            .tag = kinds[r] == ZX01_BOOL ? ZX_BOOLEAN : ZX_NUMBER};
  }
  FastLoop *l = fast_open(&t->e, &t->code, &t->flow, head);
  l->typed = 1;
  uint32_t count = fast_body(l) && !l->calls ? fast_find(l) : 0;
  if (!count || l->source_count || !typed_gains(l)) {
    fast_dispose(l);
    return;
  }
  FastPart parts[4];
  fast_parts(l, parts);
  fast_function(l, t->functions, parts, count);
  for (int i = 0; i < 4; i++) {
    free(parts[i].text);
  }
  t->used = t->e.calls->storage->helpers = 1;
  const uint64_t *live = t->flow.entry + (size_t)t->flow.block[head] * t->flow.width;
  for (uint32_t r = 0; r < f->registers; r++) {
    if (copy_live(live, r) && typed_framed(kinds[r])) {
      typed_frame(e, r, kinds[r], 0);
    }
  }
  typed_printf(out,
               "  %%fast%u = call i32 @fast_zx_%u_%u(ptr null, ptr %%fast_frame, ptr "
               "null)\n  switch i32 %%fast%u, label %%slow%u [",
               head, t->e.id, head, head, head);
  for (uint32_t n = 0; n < l->resumes; n++) {
    typed_printf(out, "i32 %u, label %%back%u.%u ", n + 1, head, n);
  }
  typed_puts(out, "]\n");
  for (uint32_t n = 0; n < l->resumes; n++) {
    uint32_t to = l->resume[n], from = to;
    const uint64_t *after =
        to > head && to < l->end
            ? l->live + (size_t)(to - head) * t->flow.width
            : t->flow.entry + (size_t)t->flow.block[to] * t->flow.width;
    while (from && !t->flow.label[from]) {
      from--;
    }
    memcpy(t->now, t->kinds + (size_t)t->flow.block[to] * f->registers, f->registers);
    for (; from < to; from++) {
      typed_step(f, from, t->now);
    }
    typed_printf(out, "back%u.%u:\n", head, n);
    for (uint32_t r = 0; r < f->registers; r++) {
      int set = 0;
      for (uint32_t pc = l->head; pc < l->end && !set && copy_live(after, r); pc++) {
        const ZxInstruction *op = f->code + pc;
        set = fast_inside(l, pc) && op->count && copy_operand(op, 0) & OPERAND_WRITES &&
              op->args[0] == r;
      }
      if (set && typed_framed(t->now[r])) {
        typed_frame(e, r, t->now[r], 1);
      }
    }
    typed_printf(out, "  br label %%L%u\n", to);
    label[to] = 1;
  }
  typed_printf(out, "slow%u:\n", head);
  for (uint32_t pc = head; pc < l->end; pc++) {
    t->covered[pc] |= (unsigned char)fast_inside(l, pc);
  }
  fast_dispose(l);
}
#endif
