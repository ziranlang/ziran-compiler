#ifndef ZIRAN_NATIVE_REGISTER_COPIES_H
#define ZIRAN_NATIVE_REGISTER_COPIES_H

/* The image reader turns reads and writes of private locals into register
 * copies. Read the original register instead, let an operation write its final
 * register, and drop copies nothing reads. A dropped copy becomes a copy onto
 * itself, so positions, branch targets and fused patterns stay as they were.
 * Registers keep their values wherever another block, a loop path or the
 * interpreter can take over. */
typedef struct {
  ZxFunction f;
  uint32_t *words;
  uint32_t *reader; /* The one call that reads a constant, plus one, or 0. */
  /* Of the registers of F, the last HOMES are homes of numbers (number_homes.h).
     SLOTS names the frame register each one stands for. */
  uint32_t homes, *slots;
  unsigned char *heap; /* Registers whose place in the frame may hold an object. */
} ForwardedCode;

struct CopyFlow;
static void number_homes(const struct CopyFlow *, ForwardedCode *, size_t,
                         const NativeCalls *, const ZxFunction *);

/* What OP does with operand K. Operations not listed may do anything with every
 * operand, so nothing moves past them unseen. */
static int copy_operand(const ZxInstruction *op, uint32_t k) {
  uint32_t first, last = UINT32_MAX;
  uint32_t named = UINT32_MAX; /* The word that names a function or a method. */
  int writes = 1;
  switch (op->op) {
  case ZX_OP_LINE:
  case ZX_OP_JUMP:
  case ZX_OP_CLEAR:
    return 0;
  case ZX_OP_UNDEFINED:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_STRING:
  case ZX_OP_NULL:
  case ZX_OP_LOCAL_GET:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_BUILTIN:
  case ZX_OP_ARGUMENT:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_CELL_LOCAL:
  case ZX_OP_CELL_CAPTURE:
    first = UINT32_MAX;
    break;
  case ZX_OP_MOVE:
  case ZX_OP_GET:
  case ZX_OP_CALL:
  case ZX_OP_ARRAY:
  case ZX_OP_TYPED_SELECT:
    first = 1;
    break;
  case ZX_OP_ARITH:
  case ZX_OP_UNARY:
    first = 2;
    named = op->op == ZX_OP_ARITH ? 4 : 3;
    break;
  case ZX_OP_DIRECT:
  case ZX_OP_TYPED_UNBOX:
  case ZX_OP_CLOSURE:
    first = 2;
    break;
  case ZX_OP_METHOD:
    first = 1;
    named = 2;
    break;
  case ZX_OP_I32:
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
    first = 3;
    break;
  case ZX_OP_TYPED_CONVERT:
    first = 4;
    break;
  case ZX_OP_OBJECT:
    /* A name before each value. */
    first = 1;
    named = k | 1;
    break;
  case ZX_OP_SET:
    first = writes = 0;
    break;
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
  case ZX_OP_THROW:
    first = last = writes = 0;
    break;
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_CAPTURE_SET:
    writes = 0;
    first = 1;
    break;
  case ZX_OP_GLOBAL_SET:
    writes = 0;
    first = 2;
    break;
  default:
    return -1;
  }
  return (writes && !k ? OPERAND_WRITES : 0) |
         (k >= first && k <= last && k != named ? OPERAND_READS : 0);
}

typedef struct CopyFlow {
  const ZxFunction *f;
  unsigned char *label;
  uint32_t *block; /* Block number of each labelled position. */
  uint64_t *entry; /* Registers read before they are written, per block. */
  uint32_t count, width;
} CopyFlow;

static void copy_bit(uint64_t *set, const ZxFunction *f, uint32_t reg, int on) {
  if (reg < f->registers) {
    uint64_t bit = UINT64_C(1) << reg % 64;
    set[reg / 64] = on ? set[reg / 64] | bit : set[reg / 64] & ~bit;
  }
}

static int copy_live(const uint64_t *set, uint32_t reg) {
  return set[reg / 64] >> reg % 64 & 1;
}

/* Step LIVE from after OP to before it. */
static void copy_step(const ZxFunction *f, const ZxInstruction *op, uint64_t *live) {
  if (op->op == ZX_OP_MOVE && op->args[0] == op->args[1]) {
    return;
  }
  if (op->op == ZX_OP_CLEAR) {
    for (uint32_t n = 0; n < op->args[1]; n++) {
      copy_bit(live, f, op->args[0] + n, 0);
    }
    return;
  }
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) == OPERAND_WRITES) {
      copy_bit(live, f, op->args[k], 0);
    }
  }
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS) {
      copy_bit(live, f, op->args[k], 1);
    }
  }
}

/* Registers read after the block that ends before END. */
static void copy_exit(const CopyFlow *flow, uint32_t end, uint64_t *live) {
  const ZxInstruction *last = flow->f->code + end - 1;
  memset(live, 0, flow->width * sizeof *live);
  uint32_t next[2], count = 0;
  if (last->op == ZX_OP_JUMP || last->op == ZX_OP_BRANCH) {
    next[count++] = last->args[last->op == ZX_OP_BRANCH];
  }
  if (end < flow->f->length && last->op != ZX_OP_JUMP && last->op != ZX_OP_RETURN &&
      last->op != ZX_OP_THROW) {
    next[count++] = end;
  }
  while (count--) {
    const uint64_t *entry =
        flow->entry + (size_t)flow->block[next[count]] * flow->width;
    for (uint32_t w = 0; w < flow->width; w++) {
      live[w] |= entry[w];
    }
  }
}

static void copy_liveness(CopyFlow *flow, uint64_t *live) {
  const ZxFunction *f = flow->f;
  memset(flow->entry, 0, (size_t)flow->count * flow->width * sizeof *flow->entry);
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t end = f->length, pc; end; end = pc) {
      copy_exit(flow, end, live);
      pc = end;
      do {
        copy_step(f, f->code + --pc, live);
      } while (!flow->label[pc]);
      uint64_t *entry = flow->entry + (size_t)flow->block[pc] * flow->width;
      for (uint32_t w = 0; w < flow->width; w++) {
        changed |= entry[w] != live[w];
        entry[w] = live[w];
      }
    }
  }
}

static int copy_reads(const ZxInstruction *op, uint32_t reg) {
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS && op->args[k] == reg) {
      return 1;
    }
  }
  return 0;
}

/* An operation whose result is only copied on writes the copy's register, unless
 * it also reads that register: helpers may store a result before a late read. */
static void copy_results(const CopyFlow *flow, uint64_t *live) {
  const ZxFunction *f = flow->f;
  for (uint32_t end = f->length, pc; end; end = pc) {
    copy_exit(flow, end, live);
    pc = end;
    do {
      ZxInstruction *op = f->code + --pc;
      uint32_t *a = op->args;
      if (op->op == ZX_OP_MOVE && a[0] != a[1] && !flow->label[pc] &&
          !copy_live(live, a[1]) && op[-1].op != ZX_OP_MOVE && op[-1].count &&
          copy_operand(op - 1, 0) == OPERAND_WRITES && op[-1].args[0] == a[1] &&
          !copy_reads(op - 1, a[0])) {
        op[-1].args[0] = a[0];
        a[1] = a[0];
      }
      copy_step(f, op, live);
    } while (!flow->label[pc]);
  }
}

enum { ONLY_CONSTANTS = 1, ONLY_PLAIN = 2, ONLY_UNDEFINED = 4 };

enum { RELEASE = 1, RELEASE_UNDEFINED = 2 };

/* The operands of an UNDEFINED that only empties a register which nothing reads. */
enum { RELEASE_COUNT = 2 };

/* Is the result of OP always a number or a boolean? Arithmetic gives a text, a BigInt
 * or what a language's own operator returns, unless both operands are PLAIN. */
static int plain_result(const ZxInstruction *op, int left, int right) {
  switch (op->op) {
  case ZX_OP_I32:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
  case ZX_OP_TYPED_CONVERT:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_TYPED_UNBOX:
    return 1;
  case ZX_OP_ARITH:
    return (left && right) || (op->count == 4 && op->args[1] >= 6 && op->args[1] <= 11);
  case ZX_OP_UNARY:
    return !op->args[1] || left;
  default:
    return 0;
  }
}

static int plain_operand(const ZxFunction *f, const unsigned char *only,
                         const ZxInstruction *op, uint32_t k) {
  return (op->op == ZX_OP_ARITH || op->op == ZX_OP_UNARY) && k < op->count &&
         op->args[k] < f->registers && only[op->args[k]] & ONLY_PLAIN;
}

/* What F ever writes into each register: only constants, only undefined, or only
 * constants, numbers and booleans, which hold no memory. */
static unsigned char *copy_contents(const ZxFunction *f) {
  unsigned char *only = malloc(f->registers);
  if (!only) {
    zx_error("out of memory");
  }
  memset(only, ONLY_CONSTANTS | ONLY_PLAIN | ONLY_UNDEFINED, f->registers);
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      unsigned kind = 0;
      if (!op->count || op->op == ZX_OP_CLEAR || op->args[0] >= f->registers ||
          !(copy_operand(op, 0) & OPERAND_WRITES)) {
        continue; /* An unknown operation has a negative operand and counts. */
      }
      switch (op->op) {
      case ZX_OP_UNDEFINED:
        kind = ONLY_CONSTANTS | ONLY_PLAIN | ONLY_UNDEFINED;
        break;
      case ZX_OP_NULL:
      case ZX_OP_NUMBER:
      case ZX_OP_BOOLEAN:
        kind = ONLY_CONSTANTS | ONLY_PLAIN;
        break;
      case ZX_OP_STRING:
        kind = ONLY_CONSTANTS;
        break;
      case ZX_OP_MOVE:
        kind = op->args[1] < f->registers ? only[op->args[1]] & ONLY_PLAIN : 0;
        break;
      default:
        kind = plain_result(op, plain_operand(f, only, op, 2),
                            plain_operand(f, only, op, 3))
                   ? ONLY_PLAIN
                   : 0;
      }
      if (only[op->args[0]] & ~kind) {
        only[op->args[0]] &= (unsigned char)kind;
        again = 1;
      }
    }
  }
  return only;
}

/* A copy of a constant to a variable releases what the variable held. Mark those where
 * it may hold memory, as nothing else would ever empty the register. The constant can
 * stand in a register that the whole function shares. A copy without a mark can go when
 * nothing reads it, and leaves the old value where it was. */
static void copy_releases(const CopyFlow *flow, unsigned char *releases) {
  const ZxFunction *f = flow->f;
  unsigned char *only = copy_contents(f);
  uint64_t *entry = calloc((size_t)flow->count * flow->width, sizeof *entry);
  uint64_t *held = malloc(flow->width * sizeof *held);
  uint64_t *constant = malloc(flow->width * sizeof *constant);
  if (!entry || !held || !constant) {
    zx_error("out of memory");
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      const uint32_t *a = op->args;
      if (flow->label[pc]) {
        memcpy(held, entry + (size_t)flow->block[pc] * flow->width,
               flow->width * sizeof *held);
        memset(constant, 0, flow->width * sizeof *constant);
      }
      if (op->op == ZX_OP_CLEAR) {
        for (uint32_t n = 0; n < a[1]; n++) {
          copy_bit(held, f, a[0] + n, 0);
          copy_bit(constant, f, a[0] + n, 0);
        }
      } else if (op->op == ZX_OP_MOVE && a[0] < f->registers && a[1] < f->registers) {
        int same = copy_live(constant, a[1]) || only[a[1]] & ONLY_CONSTANTS;
        if (a[0] != a[1]) {
          releases[pc] = !same || !copy_live(held, a[0]) ? 0
                         : only[a[1]] & ONLY_UNDEFINED   ? RELEASE_UNDEFINED
                                                         : RELEASE;
          copy_bit(held, f, a[0],
                   !releases[pc] && (copy_live(held, a[0]) || copy_live(held, a[1])));
          copy_bit(constant, f, a[0], same);
        }
      } else if (op->count && a[0] < f->registers &&
                 copy_operand(op, 0) & OPERAND_WRITES) {
        int fixed = op->op == ZX_OP_UNDEFINED || op->op == ZX_OP_NULL ||
                    op->op == ZX_OP_NUMBER || op->op == ZX_OP_BOOLEAN ||
                    op->op == ZX_OP_STRING;
        int plain =
            only[a[0]] & ONLY_PLAIN || plain_result(op, plain_operand(f, only, op, 2),
                                                    plain_operand(f, only, op, 3));
        copy_bit(held, f, a[0], !fixed && !plain);
        copy_bit(constant, f, a[0], fixed);
      }
      if (pc + 1 < f->length && !flow->label[pc + 1]) {
        continue;
      }
      uint32_t next[2], count = 0;
      if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
        next[count++] = a[op->op == ZX_OP_BRANCH];
      }
      if (pc + 1 < f->length && op->op != ZX_OP_JUMP && op->op != ZX_OP_RETURN &&
          op->op != ZX_OP_THROW) {
        next[count++] = pc + 1;
      }
      while (count--) {
        uint64_t *into = entry + (size_t)flow->block[next[count]] * flow->width;
        for (uint32_t w = 0; w < flow->width; w++) {
          changed |= (held[w] & ~into[w]) != 0;
          into[w] |= held[w];
        }
      }
    }
  }
  free(only);
  free(entry);
  free(held);
  free(constant);
}

/* Read the source of a copy for as long as both registers keep their value. */
static void copy_sources(const CopyFlow *flow, uint32_t *source) {
  const ZxFunction *f = flow->f;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    ZxInstruction *op = f->code + pc;
    uint32_t *a = op->args;
    if (flow->label[pc]) {
      for (uint32_t r = 0; r < f->registers; r++) {
        source[r] = r;
      }
    }
    int known = !op->count || copy_operand(op, 0) >= 0;
    for (uint32_t k = 0; known && k < op->count; k++) {
      if (copy_operand(op, k) & OPERAND_READS && a[k] < f->registers) {
        a[k] = source[a[k]];
      }
    }
    uint32_t first = a && op->count ? a[0] : 0, count = 0;
    if (op->op == ZX_OP_CLEAR) {
      count = a[1];
    } else if (op->count && copy_operand(op, 0) & OPERAND_WRITES) {
      count = 1; /* Also for an unknown operation, whose operand is negative. */
    }
    if (op->op == ZX_OP_MOVE && a[0] == a[1]) {
      continue;
    }
    for (uint32_t r = 0; count && r < f->registers; r++) {
      if (source[r] - first < count || r - first < count) {
        source[r] = r;
      }
    }
    if (op->op == ZX_OP_MOVE) {
      source[a[0]] = a[1];
    }
  }
}

static void copy_unused(const CopyFlow *flow, uint64_t *live,
                        const unsigned char *releases) {
  const ZxFunction *f = flow->f;
  for (uint32_t end = f->length, pc; end; end = pc) {
    copy_exit(flow, end, live);
    pc = end;
    do {
      ZxInstruction *op = f->code + --pc;
      uint32_t *a = op->args;
      if (op->op == ZX_OP_MOVE && !releases[pc] && !copy_live(live, a[0])) {
        a[0] = a[1];
      } else if (releases[pc] == RELEASE_UNDEFINED && !copy_live(live, a[0])) {
        op->op = ZX_OP_UNDEFINED;
        op->count = RELEASE_COUNT;
      }
      copy_step(f, op, live);
    } while (!flow->label[pc]);
  }
}

/* Loads that cannot be told from a load just before a later call. */
static int copy_load(const ZxInstruction *op) {
  return op->op == ZX_OP_STRING || op->op == ZX_OP_NUMBER || op->op == ZX_OP_GLOBAL_GET;
}

/* Find the constants and globals only one later call of their block reads. The
 * call can name them itself, so no register has to carry them. READ holds each
 * register's next reader while it is the only one. A call that may be fused with
 * the builtin before it reads registers. */
static void copy_constants(const CopyFlow *flow, uint64_t *live, uint32_t *read,
                           uint32_t *reader) {
  const ZxFunction *f = flow->f;
  for (uint32_t end = f->length, pc; end; end = pc) {
    copy_exit(flow, end, live);
    memset(read, 0, f->registers * sizeof *read);
    uint32_t effect = f->length; /* The next operation that may set a global. */
    pc = end;
    do {
      const ZxInstruction *op = f->code + --pc;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_MOVE && a[0] == a[1]) {
        continue;
      }
      if (copy_load(op) && a[0] < f->registers && read[a[0]] &&
          (op->op != ZX_OP_GLOBAL_GET || effect >= read[a[0]] - 1)) {
        reader[pc] = read[a[0]];
      }
      if (op->op == ZX_OP_CLEAR) {
        memset(read + a[0], 0, a[1] * sizeof *read);
      }
      for (uint32_t k = 0; k < op->count; k++) {
        if (copy_operand(op, k) == OPERAND_WRITES && a[k] < f->registers) {
          read[a[k]] = 0;
        }
      }
      for (uint32_t k = 0; k < op->count; k++) {
        if (copy_operand(op, k) & OPERAND_READS && a[k] < f->registers) {
          uint32_t seen = 0;
          for (uint32_t j = 1; j < op->count; j++) {
            seen += a[j] == a[k];
          }
          read[a[k]] = op->op == ZX_OP_CALL && seen == 1 &&
                               (a[0] == a[k] || !copy_live(live, a[k])) &&
                               !(pc && op[-1].op == ZX_OP_BUILTIN) &&
                               !(pc > 1 && op[-2].op == ZX_OP_BUILTIN)
                           ? pc + 1
                           : 0;
        }
      }
      if (!copy_load(op) && op->op != ZX_OP_MOVE && op->op != ZX_OP_LINE &&
          op->op != ZX_OP_CAPTURE_GET && op->op != ZX_OP_BUILTIN) {
        effect = pc;
      }
      copy_step(f, op, live);
    } while (!flow->label[pc]);
  }
}

/* Number the blocks of F and find what each of them reads. */
static int copy_flow(const ZxFunction *f, CopyFlow *flow) {
  uint32_t blocks = 1;
  unsigned char *label = calloc((size_t)f->length + 1, 1);
  uint32_t *block = calloc((size_t)f->length + 1, sizeof *block);
  if (!label || !block) {
    zx_error("out of memory");
  }
  label[0] = 1;
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t target = op->args[op->op == ZX_OP_BRANCH];
      if (target >= f->length) {
        zx_error("bad native jump");
      }
      label[target] = 1;
    }
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH || op->op == ZX_OP_RETURN ||
        op->op == ZX_OP_THROW) {
      label[i + 1] = 1;
    }
  }
  for (uint32_t i = 1; i < f->length; i++) {
    blocks += label[i];
    block[i] = blocks - 1;
  }
  uint32_t width = (f->registers + 63) / 64;
  if ((size_t)blocks * width > (1u << 20)) {
    free(label);
    free(block);
    return 0;
  }
  uint64_t *entry = malloc((size_t)blocks * width * sizeof *entry);
  uint64_t *live = malloc(width * sizeof *live);
  if (!entry || !live) {
    zx_error("out of memory");
  }
  *flow = (CopyFlow){f, label, block, entry, blocks, width};
  copy_liveness(flow, live);
  free(live);
  return 1;
}

static void copy_flow_dispose(CopyFlow *flow) {
  free(flow->label);
  free(flow->block);
  free(flow->entry);
}

static const ZxFunction *forward_registers(const ZxFunction *f, ForwardedCode *out,
                                           const NativeCalls *calls,
                                           const ZxFunction *home, int homes) {
  /* Reflection reads and writes the original frame slots across calls.
   * Those uses are invisible to instruction-only copy liveness. */
  int reflected = f->debug_scope && !(calls && calls->hidden_locals);
  if (!f->length || !f->registers || reflected) {
    return f;
  }
  size_t words = 0;
  CopyFlow flow;
  for (uint32_t i = 0; i < f->length; i++) {
    words += f->code[i].count;
  }
  if (!copy_flow(f, &flow)) {
    return f;
  }
  out->f = *f;
  out->f.code = malloc(f->length * sizeof *f->code);
  out->words = malloc((words + 1) * sizeof *out->words);
  uint64_t *live = malloc(flow.width * sizeof *live);
  uint32_t *source = malloc(f->registers * sizeof *source);
  unsigned char *releases = calloc(f->length, 1);
  out->reader = calloc(f->length, sizeof *out->reader);
  if (!out->f.code || !out->words || !out->reader || !live || !source || !releases) {
    zx_error("out of memory");
  }
  uint32_t *next = out->words;
  for (uint32_t i = 0; i < f->length; i++) {
    out->f.code[i] = f->code[i];
    out->f.code[i].args = next;
    if (f->code[i].count) {
      memcpy(next, f->code[i].args, f->code[i].count * sizeof *next);
    }
    next += f->code[i].count;
  }
  flow.f = &out->f;
  copy_results(&flow, live);
  copy_releases(&flow, releases);
  copy_sources(&flow, source);
  copy_liveness(&flow, live);
  copy_unused(&flow, live, releases);
  copy_liveness(&flow, live);
  copy_constants(&flow, live, source, out->reader);
  if (homes) {
    number_homes(&flow, out, words, calls, home);
  }
  copy_flow_dispose(&flow);
  free(live);
  free(source);
  free(releases);
  return &out->f;
}

static void forwarded_dispose(ForwardedCode *code) {
  free(code->f.code);
  free(code->words);
  free(code->reader);
  free(code->slots);
  free(code->heap);
}
#endif
