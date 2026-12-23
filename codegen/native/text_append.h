#ifndef ZIRAN_NATIVE_TEXT_APPEND_H
#define ZIRAN_NATIVE_TEXT_APPEND_H

/* A loop that builds a text, as in s += part, makes one text per step that nothing but
 * the next step reads. Follow that text around the loop through its copies. When only
 * additions and reads of its length use it, compiled code remembers the text that the
 * last step made in %text<N> and lets the next step extend it in place. */
enum { APPEND_WORDS = 4, APPEND_REGISTERS = 64 * APPEND_WORDS, APPEND_LENGTH = 4096 };

typedef struct {
  uint32_t head, end; /* The loop. */
} AppendLoop;

typedef struct TextAppends {
  uint32_t *group; /* By position: the number of the loop's text, plus one, or 0. */
  AppendLoop *loops;
  uint32_t count;
} TextAppends;

/* Registers that hold the text on some way here, and those that hold it on every way.
 */
typedef struct {
  uint64_t may[APPEND_WORDS], must[APPEND_WORDS];
  int reached;
} AppendState;

static void append_mark(uint64_t *set, uint32_t reg, int on) {
  uint64_t bit = UINT64_C(1) << reg % 64;
  set[reg / 64] = on ? set[reg / 64] | bit : set[reg / 64] & ~bit;
}

static void append_put(AppendState *s, uint32_t reg, int may, int must) {
  append_mark(s->may, reg, may);
  append_mark(s->must, reg, must);
}

static int append_merge(AppendState *to, const AppendState *from) {
  if (!to->reached) {
    *to = *from;
    return to->reached = 1;
  }
  AppendState old = *to;
  for (uint32_t w = 0; w < APPEND_WORDS; w++) {
    to->may[w] |= from->may[w];
    to->must[w] &= from->must[w];
  }
  return memcmp(&old, to, sizeof old) != 0;
}

static int append_length_key(const NativeCalls *calls, const ZxInstruction *op,
                             uint32_t reg) {
  static const char name[] = "length";
  if (op->op != ZX_OP_STRING || op->args[0] != reg || !calls || !calls->program ||
      op->args[1] >= calls->program->string_count) {
    return 0;
  }
  const ZxHeap *text = calls->program->strings[op->args[1]].heap;
  size_t at = 0;
  while (at < text->length && at < sizeof name - 1 &&
         text->text[at] == (unsigned char)name[at]) {
    at++;
  }
  return at == text->length && at == sizeof name - 1;
}

static int append_at(const ZxInstruction *op) {
  return op->op == ZX_OP_ARITH && !op->args[1] && op->args[0] != op->args[2] &&
         op->args[0] != op->args[3] && op->args[2] != op->args[3];
}

/* Steps S over the operation at PC. Gives 0 when the operation may show the text to
 * anything that outlives it, or needs it as it was. */
static int append_step(const NativeCalls *calls, const ZxFunction *f, uint32_t pc,
                       AppendState *s) {
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  if (append_at(op) && copy_live(s->may, a[2])) {
    if (!copy_live(s->must, a[2]) || !register_dead_after(f, pc + 1, a[2])) {
      return 0;
    }
    for (uint32_t reg = 0; reg < f->registers; reg++) {
      if (reg != a[2] && copy_live(s->may, reg) && !register_dead_after(f, pc, reg)) {
        return 0;
      }
    }
    *s = (AppendState){.reached = 1};
    append_put(s, a[0], 1, 1);
    return 1;
  }
  if (op->op == ZX_OP_MOVE) {
    append_put(s, a[0], copy_live(s->may, a[1]), copy_live(s->must, a[1]));
    return 1;
  }
  if (op->op == ZX_OP_CLEAR) {
    for (uint32_t n = 0; n < a[1]; n++) {
      append_put(s, a[0] + n, 0, 0);
    }
    return 1;
  }
  int length = op->op == ZX_OP_GET && a[2] != a[1] && pc &&
               append_length_key(calls, op - 1, a[2]);
  for (uint32_t k = 0; k < op->count; k++) {
    int use = copy_operand(op, k);
    if (a[k] < f->registers && copy_live(s->may, a[k]) &&
        (use < 0 || use & OPERAND_READS) && !(length && k == 1)) {
      return 0;
    }
  }
  for (uint32_t k = 0; k < op->count; k++) {
    int use = copy_operand(op, k);
    if (a[k] < f->registers && use) {
      if (use < 0) {
        append_mark(s->must, a[k], 0);
      } else if (use & OPERAND_WRITES) {
        append_put(s, a[k], 0, 0);
      }
    }
  }
  return 1;
}

/* Follows the text that the addition at PC makes, inside LOOP. */
static int append_follow(const NativeCalls *calls, const ZxFunction *f, AppendLoop loop,
                         uint32_t pc, AppendState *states) {
  memset(states, 0, (loop.end - loop.head) * sizeof *states);
  AppendState start = {.reached = 1};
  append_put(&start, f->code[pc].args[0], 1, 1);
  if (pc + 1 < loop.end) {
    states[pc + 1 - loop.head] = start;
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t at = loop.head; at < loop.end; at++) {
      AppendState s = states[at - loop.head];
      if (!s.reached) {
        continue;
      }
      const ZxInstruction *op = f->code + at;
      if (op->op == ZX_OP_RETURN || op->op == ZX_OP_THROW) {
        continue;
      }
      if (!append_step(calls, f, at, &s)) {
        return 0;
      }
      if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
        uint32_t to = op->args[op->op == ZX_OP_BRANCH];
        if (to >= loop.head && to < loop.end) {
          changed |= append_merge(&states[to - loop.head], &s);
        }
      }
      if (op->op != ZX_OP_JUMP && at + 1 < loop.end) {
        changed |= append_merge(&states[at + 1 - loop.head], &s);
      }
    }
  }
  return states[pc - loop.head].reached;
}

/* The end of the loop that starts at HEAD: after the last jump back to it. */
static uint32_t append_loop_end(const ZxFunction *f, uint32_t head) {
  for (uint32_t pc = f->length; pc-- > head;) {
    const ZxInstruction *op = f->code + pc;
    if ((op->op == ZX_OP_JUMP && op->args[0] == head) ||
        (op->op == ZX_OP_BRANCH && op->args[1] == head)) {
      return pc + 1;
    }
  }
  return head;
}

static TextAppends text_appends(const NativeCalls *calls, const ZxFunction *f,
                                const unsigned char *loop) {
  TextAppends found = {0};
  uint32_t additions = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    additions += (uint32_t)append_at(f->code + pc);
  }
  if (!additions || f->registers > APPEND_REGISTERS || f->length > APPEND_LENGTH) {
    return found;
  }
  AppendState *states = NULL;
  /* The outermost loop first: it holds more steps. */
  for (uint32_t head = 0; head < f->length; head++) {
    AppendLoop range = {head, loop[head] ? append_loop_end(f, head) : head};
    for (uint32_t pc = head; pc < range.end; pc++) {
      if (!append_at(f->code + pc) || (found.group && found.group[pc])) {
        continue;
      }
      if (!states) {
        states = malloc(f->length * sizeof *states);
        found.group = calloc(f->length, sizeof *found.group);
        found.loops = malloc(additions * sizeof *found.loops);
        if (!states || !found.group || !found.loops) {
          zx_error("out of memory");
        }
      }
      if (!append_follow(calls, f, range, pc, states)) {
        continue;
      }
      found.loops[found.count++] = range;
      for (uint32_t at = head; at < range.end; at++) {
        const ZxInstruction *op = f->code + at;
        if (append_at(op) && states[at - head].reached &&
            copy_live(states[at - head].must, op->args[2])) {
          found.group[at] = found.count;
        }
      }
    }
  }
  free(states);
  return found;
}

static void append_begin(const Emitter *e, const TextAppends *t) {
  for (uint32_t i = 0; i < t->count; i++) {
    fprintf(e->out, "  %%text%u = alloca ptr\n  store ptr null, ptr %%text%u\n", i, i);
  }
}

/* Outside its loop anything may see the text. */
static void append_label(const Emitter *e, const TextAppends *t, uint32_t pc) {
  for (uint32_t i = 0; i < t->count; i++) {
    if (pc < t->loops[i].head || pc >= t->loops[i].end) {
      fprintf(e->out, "  store ptr null, ptr %%text%u\n", i);
    }
  }
}

/* The addition at PC, whose operands have the names of its position, in the block of
 * the ordinary operation. Gives the number of its text plus one, or 0. */
static uint32_t append_try(const Emitter *e, uint32_t pc) {
  uint32_t group = e->appends && e->appends->group ? e->appends->group[pc] : 0;
  if (group) {
    fprintf(e->out,
            "  %%own%u = load ptr, ptr %%text%u\n"
            "  %%grown%u = call i32 @zx_ir_text_append(ptr %%own%u, ptr %%a%u, ptr "
            "%%b%u, ptr %%d%u)\n"
            "  %%read%u = icmp ne i32 %%grown%u, 0\n"
            "  br i1 %%read%u, label %%join%u, label %%other%u\nother%u:\n",
            pc, group - 1, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc);
  }
  return group;
}

static void append_made(const Emitter *e, uint32_t group, uint32_t pc) {
  if (group) {
    fprintf(e->out,
            "  %%made%u = call ptr @zx_ir_text_made(ptr %%a%u, ptr %%b%u, ptr "
            "%%d%u)\n  store ptr %%made%u, ptr %%text%u\n",
            pc, pc, pc, pc, pc, group - 1);
  }
}

#endif
