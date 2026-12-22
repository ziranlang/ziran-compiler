/* A loop inside a managed body can run its turns without the frame's checks.
 * Its function copies the registers in, runs whole turns on the copies and
 * writes the registers of the last finished turn back. A turn that needs
 * anything a frameless path may not do is dropped before it had any effect,
 * and the managed body runs that turn. Leaving the loop works the same way, so
 * the managed body alone decides where the loop ends.
 * Turns write nothing, so a read whose operands no turn changes has one result.
 * The first turn that reaches it keeps that result for the others.
 * The number of turns is bounded, so the managed body polls. */
enum {
  LOOP_LENGTH = 512,
  LOOP_REGISTERS = 256,
  LOOP_SETTLED = 4 /* Fewer turns than this do not repay the copies. */
};

typedef struct {
  uint32_t head, end;
  unsigned height;
  unsigned char *viable, *width, *entry; /* By position in the function. */
  unsigned char *used, *written;         /* By register, then by local. */
  unsigned char *steady;                 /* By position: reads with one result. */
} LoopPlan;

static void loop_dispose(LoopPlan *plan) {
  free(plan->viable);
  free(plan->used);
}

static unsigned loop_width(const NativeCalls *calls, const ZxFunction *f,
                           const unsigned char *boxed, uint32_t pc, uint32_t end) {
  const ZxInstruction *op = f->code + pc;
  switch (op->op) {
  case ZX_OP_SET:
  case ZX_OP_RETURN:
  case ZX_OP_CAPTURE_SET:
    return 0;
  case ZX_OP_ARGUMENT:
    return op->args[1] < f->arity && op->args[1] < STORAGE_ARGUMENTS;
  case ZX_OP_LOCAL_GET:
    return op->args[1] < f->locals && !boxed[op->args[1]];
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
    return op->args[0] < f->locals && !boxed[op->args[0]];
  default:
    return storage_width(calls, f, pc, end);
  }
}

/* What a jump to TO keeps possible: the next turn, a later instruction of this
 * turn, or nothing when it leaves the loop. */
static unsigned loop_edge(const LoopPlan *plan, uint32_t to) {
  return to == plan->head                    ? CAN_RETURN
         : to > plan->head && to < plan->end ? plan->viable[to]
                                             : 0;
}

static void loop_use(const ZxFunction *f, LoopPlan *plan, uint32_t slot, int write) {
  if (slot < f->registers + f->locals) {
    plan->used[slot] = 1;
    plan->written[slot] |= (unsigned char)write;
  }
}

/* Mark every register an instruction may name. An operand that is no register
 * only costs a copy. */
static void loop_registers(const ZxFunction *f, LoopPlan *plan, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_LINE:
  case ZX_OP_JUMP:
    return;
  case ZX_OP_BRANCH:
    loop_use(f, plan, a[0], 0);
    return;
  case ZX_OP_CLEAR:
    for (uint32_t i = 0; i < a[1]; i++) {
      loop_use(f, plan, a[0] + i, 1);
    }
    return;
  case ZX_OP_LOCAL_GET:
    loop_use(f, plan, a[0], 1);
    loop_use(f, plan, f->registers + a[1], 0);
    return;
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
    loop_use(f, plan, f->registers + a[0], 1);
    loop_use(f, plan, a[1], 0);
    return;
  default:
    for (uint32_t i = 0; i < op->count; i++) {
      if (a[i] < f->registers) {
        loop_use(f, plan, a[i], !i);
      }
    }
  }
}

/* Find the reads whose operands hold the same values in every turn. A register
 * that turns write counts only after a steady instruction of the same block. */
static void loop_steady(const ZxFunction *f, LoopPlan *plan) {
  unsigned char same[LOOP_REGISTERS];
  size_t slots = (size_t)f->registers + f->locals;
  for (uint32_t i = plan->head; i < plan->end; i++) {
    if (plan->entry[i]) {
      for (size_t n = 0; n < slots; n++) {
        same[n] = !plan->written[n];
      }
    }
    if (!plan->viable[i]) {
      continue;
    }
    const ZxInstruction *op = f->code + i;
    const uint32_t *a = op->args;
    int steady = 0;
    switch (op->op) {
    case ZX_OP_LINE:
    case ZX_OP_JUMP:
    case ZX_OP_BRANCH:
      continue;
    case ZX_OP_CLEAR:
      memset(same + a[0], 1, a[1]);
      continue;
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW:
      same[f->registers + a[0]] = same[a[1]];
      continue;
    case ZX_OP_LOCAL_GET:
      steady = same[f->registers + a[1]];
      break;
    case ZX_OP_MOVE:
      steady = same[a[1]];
      break;
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_NULL:
    case ZX_OP_UNDEFINED:
    case ZX_OP_STRING:
    case ZX_OP_ARGUMENT:
    case ZX_OP_CAPTURE_GET:
    case ZX_OP_GLOBAL_GET:
      steady = 1;
      break;
    case ZX_OP_GET:
      steady = same[a[1]] && same[a[2]];
      plan->steady[i] = (unsigned char)steady;
      break;
    case ZX_OP_CALL:
    case ZX_OP_DIRECT:
      steady = op->op == ZX_OP_DIRECT || same[a[1]];
      for (uint32_t n = 2; n < op->count; n++) {
        steady &= same[a[n]];
      }
      plan->steady[i] = (unsigned char)steady;
      break;
    default:
      for (uint32_t j = i; j < i + plan->width[i]; j++) {
        if (f->code[j].op != ZX_OP_LINE && f->code[j].count) {
          same[f->code[j].args[0]] = 0;
        }
      }
      i += plan->width[i] - 1u;
      continue;
    }
    same[a[0]] = (unsigned char)steady;
  }
}

/* Plan the loop whose turns start at HEAD, from its last jump back. */
static int plan_loop(const NativeCalls *calls, const ZxFunction *f,
                     const unsigned char *boxed, uint32_t head, LoopPlan *plan) {
  uint32_t end = 0;
  for (uint32_t i = head; i < f->length && i - head < LOOP_LENGTH; i++) {
    const ZxInstruction *op = f->code + i;
    if ((op->op == ZX_OP_JUMP && op->args[0] == head) ||
        (op->op == ZX_OP_BRANCH && op->args[1] == head)) {
      end = i + 1;
    }
  }
  if (!end || f->registers + f->locals > LOOP_REGISTERS) {
    return 0;
  }
  size_t length = (size_t)f->length + 1, slots = (size_t)f->registers + f->locals + 1;
  *plan = (LoopPlan){.head = head, .end = end, .height = 1};
  plan->viable = calloc(4, length);
  plan->used = calloc(2, slots);
  if (!plan->viable || !plan->used) {
    zx_error("out of memory");
  }
  plan->width = plan->viable + length;
  plan->entry = plan->width + length;
  plan->steady = plan->entry + length;
  plan->written = plan->used + slots;
  for (uint32_t i = head; i < end; i++) {
    plan->width[i] = (unsigned char)loop_width(calls, f, boxed, i, end);
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t i = end; i-- > head;) {
      const ZxInstruction *op = f->code + i;
      if (!plan->width[i]) {
        continue;
      }
      unsigned viable = loop_edge(plan, i + plan->width[i]);
      if (op->op == ZX_OP_JUMP) {
        viable = loop_edge(plan, op->args[0]);
      } else if (op->op == ZX_OP_BRANCH) {
        viable |= loop_edge(plan, op->args[1]);
      } else if ((op->op == ZX_OP_GET || op->op == ZX_OP_CALL ||
                  op->op == ZX_OP_DIRECT) &&
                 viable) {
        viable |= CAN_READ;
      }
      changed |= plan->viable[i] != viable;
      plan->viable[i] = (unsigned char)viable;
    }
  }
  /* Arithmetic alone already runs in place in the managed body. */
  if (!(plan->viable[head] & CAN_RETURN) || !(plan->viable[head] & CAN_READ)) {
    loop_dispose(plan);
    return 0;
  }
  plan->entry[head] = 1;
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t start = head; start < end; start++) {
      if (!plan->entry[start]) {
        continue;
      }
      for (uint32_t i = start; i < end;) {
        const ZxInstruction *op = f->code + i;
        if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP) {
          uint32_t to = op->args[op->op == ZX_OP_BRANCH];
          if (loop_edge(plan, to)) {
            again |= to <= start && !plan->entry[to];
            plan->entry[to] = 1;
          }
          if (op->op == ZX_OP_BRANCH && loop_edge(plan, i + 1)) {
            again |= !plan->entry[i + 1] && i + 1 <= start;
            plan->entry[i + 1] = 1;
          }
          break;
        }
        i += plan->width[i];
        if (!loop_edge(plan, i) || plan->entry[i]) {
          break;
        }
      }
    }
  }
  /* Only what a finished turn can run needs copies and stack depth. */
  for (uint32_t i = head; i < end; i++) {
    if (!plan->viable[i]) {
      continue;
    }
    const ZxInstruction *op = f->code + i;
    for (uint32_t j = i; j < i + plan->width[i]; j++) {
      loop_registers(f, plan, j);
    }
    if (op->op == ZX_OP_CALL || op->op == ZX_OP_DIRECT) {
      unsigned height = calls->storage->paths[storage_callee(calls, f, i) - 1].height;
      plan->height = height >= plan->height ? height + 1 : plan->height;
    }
  }
  if (plan->height > STORAGE_HEIGHT) {
    loop_dispose(plan);
    return 0;
  }
  loop_steady(f, plan);
  return 1;
}

static unsigned char *loop_boxed(const ZxFunction *f) {
  unsigned char *boxed = calloc((size_t)f->locals + 1, 1);
  if (!boxed) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    if (f->code[i].op == ZX_OP_CELL_LOCAL && f->code[i].args[1] < f->locals) {
      boxed[f->code[i].args[1]] = 1;
    }
  }
  return boxed;
}

/* Let the loop at HEAD run turns before the managed body starts the next one. */
static void run_loop(Emitter *e, const unsigned char *boxed, uint32_t head) {
  const NativeCalls *calls = e->calls;
  const ZxFunction *f = e->f;
  LoopPlan plan;
  if (!calls || !calls->storage || !f->decoded) {
    return;
  }
  StorageTargets *targets = calls->storage;
  /* Its own plan orders the paths a body may run. */
  storage_state(calls, e->id);
  if (!plan_loop(calls, f, boxed, head, &plan)) {
    return;
  }
  loop_dispose(&plan);
  if (!targets->loops) {
    targets->loops = calloc(calls->program->function_count, 1);
    targets->loop_ids =
        calloc(calls->program->function_count, sizeof *targets->loop_ids);
    if (!targets->loops || !targets->loop_ids) {
      zx_error("out of memory");
    }
  }
  if (!targets->loops[e->id]) {
    targets->loops[e->id] = 1;
    targets->loop_ids[targets->loop_count++] = e->id;
  }
  fprintf(e->out,
          "  call void @loop_zx_%u_%u(ptr %%ctx, ptr %%regs, ptr %%args, ptr "
          "%%locals)\n",
          e->id, head);
}

static void loop_destination(FILE *out, const LoopPlan *plan, uint32_t i, uint32_t to) {
  if (!loop_edge(plan, to)) {
    fputs("label %reject", out);
  } else if (to <= i) {
    fprintf(out, "label %%back%u", i);
  } else {
    fprintf(out, "label %%L%u", to);
  }
}

static void loop_slot(FILE *out, const ZxFunction *f, const char *name, uint32_t n) {
  int local = n >= f->registers;
  fprintf(out, "  %%%s%u = getelementptr %%Value, ptr %%%s, i32 %u\n", name, n,
          local ? "locals" : "held", local ? n - f->registers : n);
}

/* Copy every register a turn writes. */
static void loop_copy(FILE *out, const ZxFunction *f, const LoopPlan *plan,
                      const char *to, const char *from) {
  for (uint32_t n = 0; n < f->registers + f->locals; n++) {
    if (plan->written[n]) {
      fprintf(out, "  call void @zx_value_copy(ptr %%%s%u, ptr %%%s%u)\n", to, n, from,
              n);
    }
  }
}

/* Read once per run of the loop. Every later turn copies the kept result. */
static void loop_once(Emitter *e, const LoopPlan *plan, uint32_t i) {
  FILE *out = e->out;
  uint32_t result = e->f->code[i].args[0];
  size_t size = ((size_t)e->f->registers + 1) * sizeof *e->facts;
  RegFact *before = malloc(size);
  if (!before) {
    zx_error("out of memory");
  }
  memcpy(before, e->facts, size);
  fprintf(out,
          "  %%had%u = load i1, ptr %%has%u\n"
          "  br i1 %%had%u, label %%again%u, label %%first%u\nfirst%u:\n",
          i, i, i, i, i, i);
  storage_instruction(e, i, plan->width[i]);
  fprintf(out,
          "  call void @zx_value_copy(ptr %%once%u, ptr %%now%u)\n"
          "  store i1 true, ptr %%has%u\n"
          "  br label %%again%u\nagain%u:\n"
          "  call void @zx_value_copy(ptr %%now%u, ptr %%once%u)\n",
          i, result, i, i, i, result, i);
  /* What the first read learned doesn't hold on the way around it. */
  memcpy(e->facts, before, size);
  clear_fact(e, result);
  free(before);
}

static void loop_blocks(Emitter *e, const LoopPlan *plan) {
  FILE *out = e->out;
  const ZxFunction *f = e->f;
  for (uint32_t start = plan->head; start < plan->end; start++) {
    if (!plan->entry[start]) {
      continue;
    }
    uint32_t i = start;
    invalidate_all(e);
    fprintf(out, "L%u:\n", i);
    for (;;) {
      const ZxInstruction *op = f->code + i;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP) {
        uint32_t to = a[op->op == ZX_OP_BRANCH];
        if (op->op == ZX_OP_BRANCH) {
          predicate(e, i, a[0]);
          fprintf(out, "  br i1 %%cond%u, ", i);
          loop_destination(out, plan, i, i + 1);
          fputs(", ", out);
        } else {
          fputs("  br ", out);
        }
        loop_destination(out, plan, i, to);
        fputc('\n', out);
        if (to <= i && loop_edge(plan, to)) {
          int turn = to == plan->head;
          fprintf(out, "back%u:\n", i);
          if (turn) {
            loop_copy(out, f, plan, "keep", "now");
          }
          fprintf(out,
                  "  %%turns%u = load i32, ptr %%fuel\n"
                  "  %%left%u = sub i32 %%turns%u, 1\n"
                  "  store i32 %%left%u, ptr %%fuel\n"
                  "  %%more%u = icmp ne i32 %%left%u, 0\n"
                  "  br i1 %%more%u, label %%L%u, label %%%s\n",
                  i, i, i, i, i, i, i, to, turn ? "done" : "reject");
        }
        break;
      }
      unsigned width = plan->width[i];
      if (op->op == ZX_OP_LOCAL_GET) {
        copy_register(out, i, a[0], f->registers + a[1]);
        clear_fact(e, a[0]);
      } else if (op->op == ZX_OP_LOCAL_SET || op->op == ZX_OP_LOCAL_NEW) {
        copy_register(out, i, f->registers + a[0], a[1]);
      } else if (plan->steady[i]) {
        loop_once(e, plan, i);
      } else {
        storage_instruction(e, i, width);
      }
      i += width;
      if (!loop_edge(plan, i)) {
        fputs("  br label %reject\n", out);
        break;
      }
      if (plan->entry[i]) {
        fprintf(out, "  br label %%L%u\n", i);
        break;
      }
    }
  }
}

static void emit_loop(Emitter *e, const LoopPlan *plan) {
  FILE *out = e->out;
  const ZxFunction *f = e->f;
  uint32_t slots = f->registers + f->locals;
  char text[64];
  fprintf(out,
          "@loop_skips_%u_%u = internal global i32 0\n"
          "define internal void @loop_zx_%u_%u(ptr %%ctx, ptr %%held, ptr %%args, "
          "ptr %%locals) noinline {\nentry:\n"
          /* Only the space an entry block takes can become registers. */
          "  %%regs = alloca [%u x %%Value], align 16\n"
          "  %%kept = alloca [%u x %%Value], align 16\n"
          "  %%pass = alloca [%u x %%Value], align 16\n"
          "  %%fuel = alloca i32\n",
          e->id, plan->head, e->id, plan->head, slots, slots, STORAGE_ARGUMENTS + 2);
  for (uint32_t i = plan->head; i < plan->end; i++) {
    if (plan->steady[i]) {
      fprintf(out, "  %%once%u = alloca %%Value, align 16\n  %%has%u = alloca i1\n", i,
              i);
    }
  }
  fprintf(out,
          "  %%skips = load atomic i32, ptr @loop_skips_%u_%u monotonic, align 4\n"
          "  %%rest = icmp eq i32 %%skips, 0\n"
          "  br i1 %%rest, label %%ask, label %%skip\nskip:\n"
          "  %%fewer = sub i32 %%skips, 1\n"
          "  store atomic i32 %%fewer, ptr @loop_skips_%u_%u monotonic, align 4\n"
          "  ret void\nask:\n",
          e->id, plan->head, e->id, plan->head);
  const char *runtime = runtime_operand(out, e->calls, e->id, 0, text);
  fprintf(out,
          "  %%admit = call i32 @zx_ir_scalar_leaf(ptr %%ctx, i32 %s, i32 %u)\n"
          "  %%take = icmp ne i32 %%admit, 0\n"
          "  br i1 %%take, label %%enter, label %%refuse\nrefuse:\n  ret void\nenter:\n"
          "  store [%u x %%Value] zeroinitializer, ptr %%regs\n"
          "  store i32 %u, ptr %%fuel\n"
          "  %%callee = getelementptr %%Context, ptr %%ctx, i32 0, i32 0, i32 1\n",
          runtime, plan->height, slots, STORAGE_TURNS);
  for (uint32_t n = 0; n < f->arity && n < STORAGE_ARGUMENTS; n++) {
    fprintf(out, "  %%arg%u = getelementptr %%Value, ptr %%args, i32 %u\n", n, n);
  }
  for (uint32_t n = 0; n < slots; n++) {
    if (plan->used[n]) {
      loop_slot(out, f, "home", n);
      fprintf(out,
              "  %%now%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
              "  call void @zx_value_copy(ptr %%now%u, ptr %%home%u)\n",
              n, n, n, n);
      if (plan->written[n]) {
        fprintf(out, "  %%keep%u = getelementptr %%Value, ptr %%kept, i32 %u\n", n, n);
      }
    }
  }
  for (uint32_t i = plan->head; i < plan->end; i++) {
    if (plan->steady[i]) {
      fprintf(out, "  store i1 false, ptr %%has%u\n", i);
    }
  }
  loop_copy(out, f, plan, "keep", "now");
  fprintf(out,
          "  br label %%L%u\nreject:\n"
          "  %%unused = load i32, ptr %%fuel\n"
          "  %%few = icmp ugt i32 %%unused, %u\n"
          "  br i1 %%few, label %%pause, label %%done\npause:\n"
          "  store atomic i32 %u, ptr @loop_skips_%u_%u monotonic, align 4\n"
          "  br label %%done\ndone:\n",
          plan->head, STORAGE_TURNS - LOOP_SETTLED, STORAGE_SKIPS, e->id, plan->head);
  loop_copy(out, f, plan, "home", "keep");
  fputs("  ret void\n", out);
  loop_blocks(e, plan);
  fputs("}\n", out);
}

static void emit_loops(FILE *out, const NativeCalls *calls, uint32_t id) {
  const ZxFunction *f = calls->program->functions + id;
  RegFact *facts = calloc((size_t)f->registers + 1, sizeof *facts);
  unsigned char *boxed = loop_boxed(f), *head = calloc((size_t)f->length + 1, 1);
  Emitter e = {.out = out,
               .calls = calls,
               .f = f,
               .id = id,
               .facts = facts,
               .storage_path = 1,
               .loop_path = 1};
  if (!facts || !head) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t to = op->args[op->op == ZX_OP_BRANCH];
      head[to] |= to <= i;
    }
  }
  /* Nested loops repeat the instructions of the inner one. */
  for (uint32_t i = 0; i < f->length; i++) {
    LoopPlan plan;
    if (head[i] && plan_loop(calls, f, boxed, i, &plan)) {
      e.operand_limit += plan.end - plan.head;
      loop_dispose(&plan);
    }
  }
  e.operand_ops = calloc((size_t)e.operand_limit + 1, sizeof *e.operand_ops);
  if (!e.operand_ops) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    LoopPlan plan;
    if (head[i] && plan_loop(calls, f, boxed, i, &plan)) {
      emit_loop(&e, &plan);
      loop_dispose(&plan);
    }
  }
  emit_operands(&e);
  free(e.operand_ops);
  free(facts);
  free(boxed);
  free(head);
}
