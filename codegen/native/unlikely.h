/* Estimate the likelihood of branches around nonlocal exits. A caller tests a
 * shared signal after calls that can unwind through ordinary returns. Give LLVM
 * a hint so repeated checks do not make the rest of the body look cold. These
 * estimates never remove a check or change the portable image. */
typedef struct UnlikelyWays {
  unsigned char *fails; /* By function. */
  uint32_t signals[8][2];
  uint32_t signal_count;
} UnlikelyWays;

static int signal_slot(const UnlikelyWays *u, uint32_t module, uint32_t slot) {
  for (uint32_t i = 0; i < u->signal_count; i++) {
    if (u->signals[i][0] == module && u->signals[i][1] == slot) {
      return 1;
    }
  }
  return 0;
}

/* The read of the slot that the branch at PC compares with another register, or NULL.
 * EQUAL tells how it compares. */
static const ZxInstruction *slot_test(const ZxFunction *f, uint32_t pc, int *equal) {
  const ZxInstruction *op = f->code + pc;
  if (pc < 2 || op->op != ZX_OP_BRANCH || op[-1].op != ZX_OP_TYPED_COMPARE ||
      op[-1].args[0] != op->args[0] || op[-1].args[1] != ZX01_I64 ||
      op[-1].args[2] > 1) {
    return NULL;
  }
  *equal = !op[-1].args[2];
  const ZxInstruction *read = op - 2;
  if (read->op == ZX_OP_TYPED_CONST && pc > 2 && read->args[0] == op[-1].args[4]) {
    read--;
  }
  return read->op == ZX_OP_GLOBAL_GET && read->args[0] == op[-1].args[3] ? read : NULL;
}

/* Whether the instruction at PC throws or leaves a signal behind. */
static int raises(const UnlikelyWays *u, const ZxFunction *f, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  if (op->op == ZX_OP_DIRECT) {
    return u->fails[op->args[1]];
  }
  if (op->op == ZX_OP_THROW) {
    return 1;
  }
  if (op->op != ZX_OP_GLOBAL_SET || !signal_slot(u, op->args[0], op->args[1])) {
    return 0;
  }
  uint32_t value = op->args[2];
  while (pc--) {
    op = f->code + pc;
    if (op->op == ZX_OP_TYPED_CONST && op->args[0] == value) {
      return op->args[2] || op->args[3];
    }
  }
  return 0;
}

/* The slot test at PC: 1 when a signal falls through, -1 when it jumps, and 0 when the
 * instruction is not such a test. */
static int signal_test(const UnlikelyWays *u, const ZxFunction *f, uint32_t pc) {
  int equal;
  const ZxInstruction *read = slot_test(f, pc, &equal);
  return !read || !signal_slot(u, read->args[1], read->args[2]) ? 0 : equal ? -1 : 1;
}

/* Marks in RETURNS the instructions that can reach a return without a signal. */
static void quiet_returns(const UnlikelyWays *u, const ZxFunction *f,
                          unsigned char *returns) {
  memset(returns, 0, (size_t)f->length + 1);
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t pc = f->length; pc--;) {
      const ZxInstruction *op = f->code + pc;
      int quiet = returns[pc + 1];
      if (returns[pc]) {
        continue;
      }
      if (op->op == ZX_OP_RETURN) {
        quiet = 1;
      } else if (op->op == ZX_OP_JUMP) {
        quiet = returns[op->args[0]];
      } else if (op->op == ZX_OP_BRANCH) {
        int signal = signal_test(u, f, pc), target = returns[op->args[1]];
        quiet = signal ? (signal > 0 ? target : quiet) : quiet | target;
      } else if (raises(u, f, pc)) {
        quiet = 0;
      }
      if (quiet) {
        returns[pc] = 1;
        changed = 1;
      }
    }
  }
}

static UnlikelyWays unlikely_ways(const ZxProgram *p, const unsigned char *typed) {
  UnlikelyWays u = {.fails = calloc(p->function_count + (size_t)1, 1)};
  unsigned char *returns = NULL;
  uint32_t longest = 0;
  if (!u.fails) {
    zx_error("out of memory");
  }
  for (uint32_t id = 0; typed && id < p->function_count; id++) {
    const ZxFunction *f = p->functions + id;
    TypedEmitter t = {.f = f};
    for (uint32_t pc = 3; typed[id] && pc < f->length; pc++) {
      int equal;
      const ZxInstruction *read = slot_test(f, pc, &equal);
      if (read && read > f->code && read[-1].op == ZX_OP_DIRECT &&
          !signal_slot(&u, read->args[1], read->args[2]) &&
          u.signal_count < sizeof u.signals / sizeof *u.signals) {
        /* Do not mistake an arbitrary comparison with a global for an
         * unwind check. The constant can have been hoisted out of a loop. */
        uint64_t bits;
        if (!t.only) {
          t.only = typed_definitions(f);
        }
        if (!typed_known(&t, f->code[pc - 1].args[4], ZX01_I64, &bits) || bits) {
          continue;
        }
        u.signals[u.signal_count][0] = read->args[1];
        u.signals[u.signal_count++][1] = read->args[2];
      }
    }
    free(t.only);
    longest = f->length > longest ? f->length : longest;
  }
  if (u.signal_count && !(returns = malloc((size_t)longest + 1))) {
    zx_error("out of memory");
  }
  for (int changed = u.signal_count > 0; changed;) {
    changed = 0;
    for (uint32_t id = 0; id < p->function_count; id++) {
      const ZxFunction *f = p->functions + id;
      uint32_t pc = 0;
      while (!u.fails[id] && pc < f->length && !raises(&u, f, pc)) {
        pc++;
      }
      if (!u.fails[id] && pc < f->length) {
        quiet_returns(&u, f, returns);
        u.fails[id] = !returns[0];
        changed |= u.fails[id];
      }
    }
  }
  free(returns);
  return u;
}

/* The LLVM weights of the branch at PC. */
static const char *branch_weight(const UnlikelyWays *u, const ZxFunction *f,
                                 uint32_t pc, const unsigned char *returns) {
  int target = returns[f->code[pc].args[1]], signal = signal_test(u, f, pc);
  int likely = signal ? -signal : returns[pc + 1] - target;
  return likely > 0 ? ", !prof !8" : likely < 0 ? ", !prof !18" : "";
}
