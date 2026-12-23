#ifndef ZIRAN_NATIVE_NUMBER_HOMES_H
#define ZIRAN_NATIVE_NUMBER_HOMES_H

/* A managed body keeps its registers in the frame, where the collector and the
 * runtime find them. In a function with a loop, values that are never heap
 * values get a home in the body instead, which LLVM turns into machine
 * registers. An operation that hands register numbers to the runtime writes
 * the numbers it reads to the frame first.
 *
 * A home is one register's share of such values. Definitions that can reach the
 * same read belong together, and one that may be a heap value keeps all of them
 * in the frame. Homes are numbered after the registers of the function. */
typedef struct {
  const CopyFlow *flow;
  const uint32_t *words;
  uint32_t *web;     /* Union-find over definitions, position plus one. 0: frame. */
  uint32_t *operand; /* The definition each operand names. */
  uint32_t *entry;   /* The definition that reaches each block, per register. */
  uint32_t *start;   /* The position of each block. */
  unsigned char *reached;
} HomeWebs;

static uint32_t home_web(uint32_t *web, uint32_t def) {
  while (web[def] != def) {
    web[def] = web[web[def]];
    def = web[def];
  }
  return def;
}

static void home_join(uint32_t *web, uint32_t a, uint32_t b) {
  a = home_web(web, a);
  b = home_web(web, b);
  web[a > b ? a : b] = a > b ? b : a;
}

static void home_step(HomeWebs *w, uint32_t pc, uint32_t *now) {
  const ZxFunction *f = w->flow->f;
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  if (op->op == ZX_OP_CLEAR) {
    memset(now + a[0], 0, a[1] * sizeof *now);
    return;
  }
  if (!op->count || (op->op == ZX_OP_MOVE && a[0] == a[1])) {
    return;
  }
  if (copy_operand(op, 0) < 0) {
    for (uint32_t k = 0; k < op->count; k++) {
      if (a[k] < f->registers) {
        home_join(w->web, now[a[k]], 0);
        now[a[k]] = 0;
      }
    }
    return;
  }
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS) {
      w->operand[a + k - w->words] = now[a[k]];
    }
  }
  if (copy_operand(op, 0) & OPERAND_WRITES) {
    w->operand[a - w->words] = now[a[0]] = pc + 1;
  }
}

/* Find which definitions belong together. Each block is read once: joining two
 * definitions also joins what an earlier visit took from either. */
static void home_webs(HomeWebs *w, uint32_t *work, uint32_t *now) {
  const CopyFlow *flow = w->flow;
  const ZxFunction *f = flow->f;
  uint32_t count = 1;
  w->reached[0] = 1;
  work[0] = 0;
  while (count) {
    uint32_t b = work[--count], pc = w->start[b];
    memcpy(now, w->entry + (size_t)b * f->registers, f->registers * sizeof *now);
    do {
      home_step(w, pc++, now);
    } while (pc < f->length && !flow->label[pc]);
    const ZxInstruction *last = f->code + pc - 1;
    uint32_t next[2], targets = 0;
    if (last->op == ZX_OP_JUMP || last->op == ZX_OP_BRANCH) {
      next[targets++] = last->args[last->op == ZX_OP_BRANCH];
    }
    if (pc < f->length && last->op != ZX_OP_JUMP && last->op != ZX_OP_RETURN &&
        last->op != ZX_OP_THROW) {
      next[targets++] = pc;
    }
    while (targets--) {
      uint32_t to = flow->block[next[targets]];
      uint32_t *entry = w->entry + (size_t)to * f->registers;
      const uint64_t *live = flow->entry + (size_t)to * flow->width;
      for (uint32_t r = 0; r < f->registers; r++) {
        if (!copy_live(live, r)) {
          continue;
        }
        if (w->reached[to]) {
          home_join(w->web, entry[r], now[r]);
        } else {
          entry[r] = now[r];
        }
      }
      if (!w->reached[to]) {
        w->reached[to] = 1;
        work[count++] = to;
      }
    }
  }
}

/* Whether the result is never a heap value, whatever the operands are. */
static int home_result(const ZxInstruction *op) {
  switch (op->op) {
  case ZX_OP_UNDEFINED:
  case ZX_OP_NULL:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_I32:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
  case ZX_OP_TYPED_CONVERT:
  case ZX_OP_TYPED_CONST:
    return 1;
  case ZX_OP_TYPED_UNBOX:
    return op->args[1] <= ZX01_F64;
  }
  return 0;
}

/* Leave every definition that may be a heap value in the frame, and with it all
 * that belong to it. A copy is as plain as what it copies. */
static void home_plain(HomeWebs *w, const NativeCalls *calls, const ZxFunction *home,
                       const uint32_t *reader) {
  const CopyFlow *flow = w->flow;
  const ZxFunction *f = flow->f;
  RegisterFlow kinds = register_flow(f, flow->label, calls, home);
  FlowFact *state = calloc(f->registers, sizeof *state);
  uint32_t *copies = malloc((f->length + (size_t)1) * sizeof *copies), count = 0;
  if (!state || !copies) {
    zx_error("out of memory");
  }
  for (uint32_t b = 0; b < flow->count; b++) {
    if (!w->reached[b]) {
      continue;
    }
    uint32_t pc = w->start[b];
    if (kinds.entry && kinds.entry[pc]) {
      memcpy(state, kinds.entry[pc], f->registers * sizeof *state);
    } else {
      memset(state, 0, f->registers * sizeof *state);
    }
    do {
      const ZxInstruction *op = f->code + pc;
      flow_step(f, op, state, calls, home);
      if (!op->count || copy_operand(op, 0) != OPERAND_WRITES ||
          (op->op == ZX_OP_MOVE && op->args[0] == op->args[1])) {
        continue;
      }
      if (reader[pc]) {
        home_join(w->web, pc + 1, 0);
      } else if (home_result(op) || state[op->args[0]].kind) {
        continue;
      } else if (op->op == ZX_OP_MOVE || op->op == ZX_OP_TYPED_SELECT) {
        copies[count++] = pc;
      } else {
        home_join(w->web, pc + 1, 0);
      }
    } while (++pc < f->length && !flow->label[pc]);
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t i = 0; i < count; i++) {
      const ZxInstruction *op = f->code + copies[i];
      const uint32_t *from = w->operand + (op->args - w->words);
      if (!home_web(w->web, copies[i] + 1)) {
        continue;
      }
      for (uint32_t k = op->op == ZX_OP_MOVE ? 1 : 2; k < op->count; k++) {
        if (!home_web(w->web, from[k])) {
          home_join(w->web, copies[i] + 1, 0);
          changed = 1;
          break;
        }
      }
    }
  }
  free(kinds.entry);
  free(kinds.storage);
  free(state);
  free(copies);
}

/* Give the operands of plain definitions their homes. */
static void home_operands(HomeWebs *w, ForwardedCode *out) {
  const CopyFlow *flow = w->flow;
  ZxFunction *f = &out->f;
  uint32_t *home = calloc(f->registers, sizeof *home);
  out->slots = malloc(f->registers * sizeof *out->slots);
  out->heap = calloc(f->registers, 1);
  if (!home || !out->slots || !out->heap) {
    zx_error("out of memory");
  }
  for (uint32_t b = 0; b < flow->count; b++) {
    for (uint32_t pc = w->start[b]; w->reached[b] && pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      for (uint32_t k = 0; k < op->count; k++) {
        if (w->operand[op->args + k - w->words] &&
            home_web(w->web, w->operand[op->args + k - w->words])) {
          uint32_t reg = op->args[k];
          if (!home[reg]) {
            out->slots[out->homes++] = reg;
            home[reg] = f->registers + out->homes;
          }
          op->args[k] = home[reg] - 1;
        } else if (op->args[k] < f->registers && copy_operand(op, k) & OPERAND_WRITES) {
          out->heap[op->args[k]] = 1;
        }
      }
      if (flow->label[pc + 1]) {
        break;
      }
    }
  }
  f->registers += out->homes;
  free(home);
}

/* FLOW describes the final code of OUT. */
static void number_homes(const CopyFlow *flow, ForwardedCode *out, size_t words,
                         const NativeCalls *calls, const ZxFunction *home) {
  const ZxFunction *f = flow->f;
  int loops = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    loops |= (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) &&
             op->args[op->op == ZX_OP_BRANCH] <= pc;
  }
  if (!loops || f->debug_scope || (size_t)flow->count * f->registers > 1u << 20) {
    return;
  }
  HomeWebs w = {.flow = flow,
                .words = out->words,
                .web = malloc(((size_t)f->length + 1) * sizeof *w.web),
                .operand = calloc(words + 1, sizeof *w.operand),
                .entry = calloc((size_t)flow->count * f->registers, sizeof *w.entry),
                .start = calloc(flow->count, sizeof *w.start),
                .reached = calloc(flow->count, 1)};
  uint32_t *work = malloc(flow->count * sizeof *work);
  uint32_t *now = malloc(f->registers * sizeof *now);
  if (!w.web || !w.operand || !w.entry || !w.start || !w.reached || !work || !now) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i <= f->length; i++) {
    w.web[i] = i;
  }
  for (uint32_t pc = f->length; pc--;) {
    w.start[flow->block[pc]] = pc;
  }
  home_webs(&w, work, now);
  home_plain(&w, calls, home, out->reader);
  home_operands(&w, out);
  free(w.web);
  free(w.operand);
  free(w.entry);
  free(w.start);
  free(w.reached);
  free(work);
  free(now);
}

/* Empties the registers of the releases from PC on that stand side by side, and gives
 * the position after them. Three or more take one call with a bit for each. */
static uint32_t release_registers(Emitter *e, uint32_t pc, const unsigned char *label) {
  const ZxInstruction *code = e->f->code;
  uint32_t frame = e->homes ? frame_registers(e) : e->f->registers;
  uint32_t first = UINT32_MAX, last = 0, end = pc, count = 0;
  for (uint32_t i = pc;
       i < e->f->length && (i == pc || !(label[i] || (e->resume && e->resume[i])));
       i++) {
    uint32_t reg = code[i].args ? code[i].args[0] : 0;
    if (code[i].op == ZX_OP_UNDEFINED && code[i].count == RELEASE_COUNT) {
      if (reg < frame) {
        uint32_t low = first < reg ? first : reg, high = last > reg ? last : reg;
        if (high - low > 63) {
          break;
        }
        first = low;
        last = high;
        count++;
      }
      end = i + 1;
    } else if (code[i].op != ZX_OP_MOVE || reg != code[i].args[1]) {
      break;
    }
  }
  uint64_t mask = 0;
  for (uint32_t i = pc; i < end; i++) {
    uint32_t reg = code[i].args[0];
    if (code[i].op != ZX_OP_UNDEFINED || reg >= frame) {
      continue;
    }
    mask |= UINT64_C(1) << (reg - first);
    if (count < 3) {
      address(e, i, "d", reg);
      fprintf(e->out, "  store i32 %d, ptr %%d%u\n", ZX_VOID, i);
    }
  }
  if (count >= 3) {
    address(e, pc, "d", first);
    fprintf(e->out, "  call void @zx_release_registers(ptr %%d%u, i64 %" PRIu64 ")\n",
            pc, mask);
  }
  return end;
}

/* A variable that is set to a number lets go of the object it held, whose place
 * is still in the frame. */
static void release_frame(Emitter *e, const ForwardedCode *code, uint32_t reg) {
  uint32_t frame = frame_registers(e);
  if (e->homes && reg >= frame && code->heap[code->slots[reg - frame]]) {
    uint32_t n = e->copies++;
    fprintf(e->out,
            "  %%free%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
            "  store %%Value zeroinitializer, ptr %%free%u\n",
            n, code->slots[reg - frame], n);
  }
}

/* Whether a jump from PC back to TO must give the collector a turn. The rare
 * ways of an operation do that themselves, so a loop that only allocates there
 * needs nothing more. */
static int needs_poll(const Emitter *e, uint32_t to, uint32_t pc) {
  return to <= pc && !(e->homes && to >= e->runtime_end);
}

#endif
