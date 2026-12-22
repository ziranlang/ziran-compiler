/* A frameless path executes a bounded acyclic part of a synchronous body.
 * Before admission it can only read live values and write private registers.
 * It may run other paths that write nothing at all.
 * Any missing guard goes back to the original call with its inputs intact.
 * The only permitted heap write immediately precedes a proven return. */
enum {
  STORAGE_LIMIT = 384,
  STORAGE_REGISTERS = 96,
  STORAGE_HEIGHT = 8,
  STORAGE_ARGUMENTS = 8,
  CAN_RETURN = 1,
  CAN_READ = 2
};

typedef struct {
  unsigned char viable[STORAGE_LIMIT + 1];
  unsigned char width[STORAGE_LIMIT];
  unsigned char entry[STORAGE_LIMIT + 1];
  uint32_t end, arguments;
  int writes;
  unsigned height; /* Calls deep, itself included. */
} StoragePlan;

/* Cache eligibility once per program. Queue only referenced paths, once
 * per consuming LLVM unit. No module scans the whole program for its calls. */
enum { STORAGE_UNKNOWN, STORAGE_REJECTED, STORAGE_READY, STORAGE_QUEUED };

enum { PATH_WRITES = 1, PATH_BOUND = 2 };

typedef struct {
  unsigned char state, flags, arguments, height;
  uint32_t order; /* When its plan finished. A path runs only earlier ones. */
} StoragePath;

typedef struct StorageTargets {
  StoragePath *paths;
  uint32_t *ids, count, finished;
  uint32_t *members; /* Per string constant: the one function stored by it, plus one. */
} StorageTargets;

static int pure_path(const NativeCalls *calls, uint32_t user, uint32_t id);

/* The function a call inside a path reaches, plus one. A straight look back is
 * enough to choose it, because the path checks the live callee. */
static uint32_t storage_callee(const NativeCalls *calls, const ZxFunction *f,
                               uint32_t pc) {
  uint32_t reg = f->code[pc].args[1];
  for (uint32_t i = pc, seen = 0; i-- && seen < 32; ++seen) {
    const ZxInstruction *op = f->code + i;
    const uint32_t *a = op->args;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH || op->op == ZX_OP_RETURN) {
      break;
    }
    if (op->op == ZX_OP_LINE || !op->count || a[0] != reg) {
      continue;
    }
    if (op->op == ZX_OP_MOVE) {
      reg = a[1];
      continue;
    }
    return op->op == ZX_OP_GLOBAL_GET ? binding_target(calls, a[1], a[2]) : 0;
  }
  return 0;
}

/* Only a fully consumed builtin can disappear. No call may observe a different
 * callee, including on a jump directly into the argument move or call. */
static unsigned storage_builtin(const ZxFunction *f, uint32_t pc, uint32_t end) {
  const ZxInstruction *op = f->code + pc;
  uint32_t reg = op->args[0], kind = op->args[1];
  int same = kind == ZX_BUILTIN_SAME_VALUE;
  if (pc + 1 >= end ||
      (!same && kind != ZX_BUILTIN_VALUE_TYPE && kind != ZX_BUILTIN_IS_BYTES &&
       kind != ZX_BUILTIN_IS_CLOSURE && kind != ZX_BUILTIN_LENGTH_OF)) {
    return 0;
  }
  unsigned at = 1;
  if (!same && op[1].op == ZX_OP_MOVE && op[1].args[0] != reg && op[1].args[1] != reg &&
      pc + 2 < end) {
    at = 2;
  }
  const ZxInstruction *call = op + at;
  if (call->op != ZX_OP_CALL || call->count != (same ? 4u : 3u) ||
      call->args[1] != reg || call->args[2] == reg || (same && call->args[3] == reg) ||
      (at == 2 && call->args[2] != op[1].args[0]) ||
      (call->args[0] != reg && !register_dead_after(f, pc + at + 1, reg))) {
    return 0;
  }
  return at + 1;
}

static unsigned storage_width(const NativeCalls *calls, const ZxFunction *f,
                              uint32_t pc, uint32_t end) {
  const ZxProgram *p = calls->program;
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_LINE:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_NULL:
  case ZX_OP_UNDEFINED:
  case ZX_OP_MOVE:
  case ZX_OP_GET:
    return 1;
  case ZX_OP_CLEAR:
    return a[0] <= f->registers && a[1] <= f->registers - a[0];
  case ZX_OP_TYPED_SELECT:
  case ZX_OP_TYPED_CONVERT:
  case ZX_OP_I32:
  case ZX_OP_BINARY:
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
    return 1;
  case ZX_OP_SET: {
    /* A store is allowed only at the last effect, immediately before the
     * return. No late guard, callback, allocation or second store can fail. */
    uint32_t j = pc + 1;
    while (j < end && j - pc < 5 &&
           (f->code[j].op == ZX_OP_LINE || f->code[j].op == ZX_OP_CLEAR)) {
      ++j;
    }
    if (j >= end || f->code[j].op != ZX_OP_RETURN) {
      return 0;
    }
    uint32_t result = f->code[j].args[0];
    for (uint32_t k = pc + 1; k < j; ++k) {
      const uint32_t *clear = f->code[k].args;
      if (f->code[k].op == ZX_OP_CLEAR &&
          (clear[0] > f->registers || clear[1] > f->registers - clear[0] ||
           (result >= clear[0] && result - clear[0] < clear[1]))) {
        return 0;
      }
    }
    return j - pc + 1;
  }
  case ZX_OP_ARGUMENT:
    return a[1] < STORAGE_ARGUMENTS;
  case ZX_OP_STRING:
    return a[1] < p->string_count;
  case ZX_OP_CAPTURE_GET:
    return a[1] < f->captures;
  case ZX_OP_CALL: {
    uint32_t target = storage_callee(calls, f, pc);
    return target && op->count - 2 >= p->functions[target - 1].arity &&
           pure_path(calls, (uint32_t)(f - p->functions), target - 1);
  }
  case ZX_OP_GLOBAL_GET:
    return a[1] < p->module_count && a[2] < p->modules[a[1]].slots;
  case ZX_OP_UNARY:
    return a[1] <= 3;
  case ZX_OP_TYPED_UNBOX:
    return a[1] == ZX01_F64 || a[1] == ZX01_BOOL;
  case ZX_OP_BUILTIN:
    return storage_builtin(f, pc, end);
  default:
    return 0;
  }
}

static unsigned storage_edge(const StoragePlan *plan, uint32_t pc, uint32_t to) {
  return to > pc && to < plan->end ? plan->viable[to] : 0;
}

static int plan_storage(const NativeCalls *calls, const ZxFunction *f,
                        StoragePlan *plan) {
  if (!f->decoded || !f->code || !f->length || f->arity > STORAGE_ARGUMENTS ||
      (f->result != 255 && f->result != ZX_RESULT_PACK) ||
      f->registers > STORAGE_REGISTERS || !zx_untyped_signature(f)) {
    return 0;
  }
  memset(plan, 0, sizeof *plan);
  plan->arguments = f->arity;
  plan->height = 1;
  plan->end = f->length < STORAGE_LIMIT ? f->length : STORAGE_LIMIT;
  for (uint32_t i = plan->end; i--;) {
    const ZxInstruction *op = f->code + i;
    unsigned width = storage_width(calls, f, i, plan->end);
    if (!width) {
      continue;
    }
    plan->width[i] = width;
    if (op->op == ZX_OP_CALL) {
      unsigned inner = calls->storage->paths[storage_callee(calls, f, i) - 1].height;
      plan->height = inner >= plan->height ? inner + 1 : plan->height;
    }
    unsigned viable = plan->viable[i + width];
    if (op->op == ZX_OP_RETURN || op->op == ZX_OP_SET) {
      viable = CAN_RETURN;
    } else if (op->op == ZX_OP_JUMP) {
      viable = storage_edge(plan, i, op->args[0]);
    } else if (op->op == ZX_OP_BRANCH) {
      viable |= storage_edge(plan, i, op->args[1]);
    } else if (op->op == ZX_OP_GET && viable) {
      viable |= CAN_READ;
    }
    plan->viable[i] = viable;
    plan->writes |= op->op == ZX_OP_SET;
    if (op->op == ZX_OP_ARGUMENT && op->args[1] >= plan->arguments) {
      plan->arguments = op->args[1] + 1;
    }
  }
  /* A pure leaf gains as much as one that reads storage: neither needs a frame. */
  if (!plan->viable[0] || plan->height > STORAGE_HEIGHT) {
    return 0;
  }
  /* Mark actual block entries. A CALL reached without the matching BUILTIN
   * has width zero and cannot become an entry. */
  plan->entry[0] = 1;
  for (uint32_t i = 0; i < plan->end; ++i) {
    if (!plan->entry[i]) {
      continue;
    }
    for (;;) {
      const ZxInstruction *op = f->code + i;
      if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP) {
        uint32_t to = op->args[op->op == ZX_OP_BRANCH];
        if (storage_edge(plan, i, to)) {
          plan->entry[to] = 1;
        }
        if (op->op == ZX_OP_BRANCH && plan->viable[i + 1]) {
          plan->entry[i + 1] = 1;
        }
        break;
      }
      if (op->op == ZX_OP_RETURN || op->op == ZX_OP_SET ||
          plan->entry[i + plan->width[i]]) {
        break;
      }
      i += plan->width[i];
    }
  }
  return 1;
}

static void storage_get(Emitter *e, uint32_t i, const uint32_t *a) {
  FILE *out = e->out;
  address(out, i, "base", a[1]);
  address(out, i, "key", a[2]);
  address(out, i, "d", a[0]);
  fprintf(out,
          "  %%slot%u = call ptr @zx_dense_slot(ptr %%base%u, ptr %%key%u, i1 false)\n"
          "  %%ok%u = icmp ne ptr %%slot%u, null\n"
          "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n"
          "  call void @zx_value_copy(ptr %%d%u, ptr %%slot%u)\n",
          i, i, i, i, i, i, i, i, i, i);
  clear_fact(e, a[0]);
}

static void storage_global(Emitter *e, uint32_t i, const uint32_t *a) {
  FILE *out = e->out;
  char module[32];
  if (e->calls->unit_bindings) {
    fprintf(out, "  %%module%u = load i32, ptr @zx_module_id_%u\n", i, a[1]);
    snprintf(module, sizeof module, "%%module%u", i);
  } else {
    snprintf(module, sizeof module, "%u", a[1]);
  }
  address(out, i, "d", a[0]);
  fprintf(out, "  call void @zx_load_slot(ptr %%ctx, ptr %%d%u, i32 %s, i32 %u)\n", i,
          module, a[2]);
  clear_fact(e, a[0]);
}

static void storage_call(Emitter *e, uint32_t pc, const ZxInstruction *op);

static void storage_instruction(Emitter *e, uint32_t i, unsigned width) {
  const ZxInstruction *op = e->f->code + i;
  const uint32_t *a = op->args;
  FILE *out = e->out;
  switch (op->op) {
  case ZX_OP_LINE:
    break;
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_NULL:
  case ZX_OP_UNDEFINED:
    literal(e, op, i);
    break;
  case ZX_OP_ARGUMENT:
    address(out, i, "d", a[0]);
    fprintf(out, "  call void @zx_value_copy(ptr %%d%u, ptr %%arg%u)\n", i, a[1]);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_STRING:
    address(out, i, "d", a[0]);
    fprintf(out,
            "  call void @zx_load_string(ptr %%ctx, ptr %%d%u, ptr getelementptr (i32, "
            "ptr @path_args%u, i32 %u))\n",
            i, e->id, operands(e, op));
    clear_fact(e, a[0]);
    break;
  case ZX_OP_CAPTURE_GET:
    address(out, i, "d", a[0]);
    fprintf(out,
            "  %%cell%u = call i1 @zx_read_capture(ptr %%callee, ptr %%d%u, ptr "
            "getelementptr (i32, ptr @path_args%u, i32 %u))\n"
            "  br i1 %%cell%u, label %%held%u, label %%reject\nheld%u:\n",
            i, i, e->id, operands(e, op), i, i, i);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_CALL:
    storage_call(e, i, op);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_MOVE:
    copy_register(out, i, a[0], a[1]);
    e->facts[a[0]] = get_fact(e, a[1]);
    break;
  case ZX_OP_GET:
    storage_get(e, i, a);
    break;
  case ZX_OP_GLOBAL_GET:
    storage_global(e, i, a);
    break;
  case ZX_OP_BUILTIN: {
    const ZxInstruction *call = op + width - 1;
    if (a[1] == ZX_BUILTIN_SAME_VALUE) {
      same_value_call(e, op, call, i, 1);
    } else if (a[1] == ZX_BUILTIN_LENGTH_OF) {
      emit_storage_read(e, op, call, i, 1);
    } else {
      tag_query_call(e, op, call, i, 1);
    }
    break;
  }
  case ZX_OP_TYPED_UNBOX:
    unbox_value(e, op, i);
    break;
  case ZX_OP_CLEAR:
    clear_registers(e, op, i);
    break;
  case ZX_OP_TYPED_SELECT:
    typed_select_op(e, op, i);
    break;
  case ZX_OP_TYPED_CONVERT:
    typed_convert_op(e, op, i);
    break;
  case ZX_OP_I32:
    i32_op(e, op, i);
    break;
  case ZX_OP_BINARY:
    binary(e, op, i);
    break;
  case ZX_OP_UNARY:
    if (a[1]) {
      unary_number(e, op, i);
    } else {
      test_value(e, op, i);
    }
    break;
  default:
    zx_error("unhandled native storage instruction");
  }
}

static void storage_destination(FILE *out, const StoragePlan *plan, uint32_t i,
                                uint32_t to) {
  if (storage_edge(plan, i, to)) {
    fprintf(out, "label %%L%u", to);
  } else {
    fputs("label %reject", out);
  }
}

/* The leaf guard checks stack space, depth, profiling and collection debt.
 * It counts the entry only after the last guard has passed. A miss takes
 * the caller's normal poll and rechecks the target before using its frame.
 * A path inside another path passes -1 and leaves the guard to the outer one. */
static void emit_storage_path(FILE *out, const NativeCalls *calls, uint32_t id,
                              const StoragePlan *plan) {
  const ZxFunction *f = calls->program->functions + id;
  RegFact facts[STORAGE_REGISTERS];
  Emitter e = {
      .out = out, .calls = calls, .f = f, .id = id, .facts = facts, .storage_path = 1};
  e.operand_ops = calloc(f->length, sizeof *e.operand_ops);
  if (!e.operand_ops) {
    zx_error("out of memory");
  }
  fprintf(out,
          "define internal i1 @storage_zx_%u(ptr %%ctx, i32 %%target, ptr %%callee, "
          "ptr %%out",
          id);
  for (uint32_t n = 0; n < plan->arguments; ++n) {
    fprintf(out, ", ptr %%arg%u", n);
  }
  fprintf(out,
          ") {\nentry:\n  %%regs = alloca [%u x %%Value], align 16\n"
          "  store [%u x %%Value] zeroinitializer, ptr %%regs\n"
          "  br label %%L0\nreject:\n  ret i1 false\n",
          f->registers, f->registers);
  for (uint32_t i = 0; i < plan->end; ++i) {
    if (!plan->entry[i]) {
      continue;
    }
    invalidate_all(&e);
    fprintf(out, "L%u:\n", i);
    for (;;) {
      const ZxInstruction *op = f->code + i;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_RETURN || op->op == ZX_OP_SET) {
        int store = op->op == ZX_OP_SET;
        if (store) {
          address(out, i, "base", a[0]);
          address(out, i, "key", a[1]);
          address(out, i, "item", a[2]);
          fprintf(out,
                  "  %%slot%u = call ptr @zx_dense_slot(ptr %%base%u, ptr %%key%u, i1 "
                  "false)\n"
                  "  %%ok%u = icmp ne ptr %%slot%u, null\n"
                  "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n",
                  i, i, i, i, i, i, i, i);
        }
        address(out, i, "rv", op[plan->width[i] - 1].args[0]);
        fprintf(out,
                "  %%inner%u = icmp eq i32 %%target, -1\n"
                "  br i1 %%inner%u, label %%commit%u, label %%outer%u\nouter%u:\n"
                "  %%admit%u = call i32 @zx_ir_scalar_leaf(ptr %%ctx, i32 %%target, "
                "i32 %u)\n"
                "  %%take%u = icmp ne i32 %%admit%u, 0\n"
                "  br i1 %%take%u, label %%commit%u, label %%reject\ncommit%u:\n",
                i, i, i, i, i, i, plan->height, i, i, i, i, i);
        if (store) {
          fprintf(out, "  call void @zx_value_copy(ptr %%slot%u, ptr %%item%u)\n", i,
                  i);
        }
        fprintf(out,
                "  call void @zx_value_copy(ptr %%out, ptr %%rv%u)\n"
                "  ret i1 true\n",
                i);
        break;
      }
      if (op->op == ZX_OP_BRANCH) {
        predicate(&e, i, a[0]);
        fprintf(out, "  br i1 %%cond%u, ", i);
        storage_destination(out, plan, i, i + 1);
        fputs(", ", out);
        storage_destination(out, plan, i, a[1]);
        fputc('\n', out);
        break;
      }
      if (op->op == ZX_OP_JUMP) {
        fprintf(out, "  br label %%L%u\n", a[0]);
        break;
      }
      unsigned width = plan->width[i];
      storage_instruction(&e, i, width);
      if (plan->entry[i + width]) {
        fprintf(out, "  br label %%L%u\n", i + width);
        break;
      }
      i += width;
    }
  }
  fputs("}\n", out);
  emit_operands(&e);
  free(e.operand_ops);
}

static void storage_dispose(StorageTargets *targets) {
  free(targets->paths);
  free(targets->ids);
  free(targets->members);
}

/* Rejected while its own plan is open, so recursion never nests in itself. */
static unsigned char storage_state(const NativeCalls *calls, uint32_t id) {
  const ZxProgram *p = calls->program;
  StorageTargets *targets = calls->storage;
  if (!targets->paths) {
    targets->paths = calloc(p->function_count, sizeof *targets->paths);
    targets->ids = calloc(p->function_count, sizeof *targets->ids);
    if (!targets->paths || !targets->ids) {
      zx_error("out of memory");
    }
  }
  StoragePath *path = targets->paths + id;
  if (path->state == STORAGE_UNKNOWN) {
    StoragePlan plan;
    path->state = STORAGE_REJECTED;
    path->order = UINT32_MAX;
    if (plan_storage(calls, p->functions + id, &plan)) {
      path->state = STORAGE_READY;
      path->arguments = (unsigned char)plan.arguments;
      path->height = (unsigned char)plan.height;
      path->flags = plan.writes ? PATH_WRITES : 0;
      path->order = targets->finished++;
    }
  }
  return path->state;
}

/* Finished paths keep their order, so planning a body again for emission makes
 * the same choices, and functions that call each other cannot nest forever. */
static int pure_path(const NativeCalls *calls, uint32_t user, uint32_t id) {
  if (!calls->storage || storage_state(calls, id) == STORAGE_REJECTED) {
    return 0;
  }
  const StoragePath *path = calls->storage->paths + id;
  return !(path->flags & PATH_WRITES) &&
         path->order < calls->storage->paths[user].order;
}

static int bound_path(const NativeCalls *calls, uint32_t id) {
  int bound = calls->storage->paths[id].flags & PATH_BOUND;
  calls->storage->paths[id].flags |= PATH_BOUND;
  return bound;
}

static int use_storage_path(const NativeCalls *calls, uint32_t id) {
  StorageTargets *targets = calls->storage;
  if (storage_state(calls, id) == STORAGE_READY) {
    targets->ids[targets->count++] = id;
    targets->paths[id].state = STORAGE_QUEUED;
  }
  return targets->paths[id].state == STORAGE_QUEUED;
}

/* Remember which function each name stores. A name with two functions predicts
 * nothing. The choice is only a guess: every use checks the live callee. */
static void member_store(uint32_t *member, uint32_t target) {
  *member = !*member || *member == target ? target : UINT32_MAX;
}

static uint32_t *member_table(const NativeCalls *calls) {
  const ZxProgram *p = calls->program;
  uint32_t *members = calloc((size_t)p->string_count + 1, sizeof *members);
  uint32_t *made = NULL, *text = NULL;
  size_t capacity = 0;
  for (uint32_t id = 0; id < p->function_count; id++) {
    const ZxFunction *f = p->functions + id;
    if (f->registers > capacity) {
      capacity = f->registers;
      made = realloc(made, capacity * sizeof *made);
      text = realloc(text, capacity * sizeof *text);
    }
    if (!members || (capacity && (!made || !text))) {
      zx_error("out of memory");
    }
    if (f->registers) {
      memset(made, 0, f->registers * sizeof *made);
      memset(text, 0, f->registers * sizeof *text);
    }
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_SET || op->op == ZX_OP_CALL) {
        uint32_t target = 0, first = op->op == ZX_OP_SET ? 0 : 2;
        for (uint32_t i = first; i < op->count && !target; i++) {
          target = a[i] < f->registers ? made[a[i]] : 0;
        }
        for (uint32_t i = first; i < op->count && target; i++) {
          if (a[i] < f->registers && text[a[i]]) {
            member_store(members + text[a[i]] - 1, target);
          }
        }
        if (op->op == ZX_OP_SET) {
          continue;
        }
      }
      if (!op->count || a[0] >= f->registers || op->op == ZX_OP_LINE ||
          op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
        continue;
      }
      int move = op->op == ZX_OP_MOVE && a[1] < f->registers;
      uint32_t target = move                      ? made[a[1]]
                        : op->op == ZX_OP_CLOSURE ? call_target(calls, a[1])
                                                  : 0;
      uint32_t name = move ? text[a[1]] : op->op == ZX_OP_STRING ? a[1] + 1 : 0;
      made[a[0]] = target;
      text[a[0]] = name;
    }
  }
  free(made);
  free(text);
  return members;
}

static uint32_t member_target(const NativeCalls *calls, uint32_t text) {
  if (!text || !calls || !calls->storage || text > calls->program->string_count) {
    return 0;
  }
  if (!calls->storage->members) {
    calls->storage->members = member_table(calls);
  }
  uint32_t target = calls->storage->members[text - 1];
  return target == UINT32_MAX ? 0 : target;
}

static int emit_storage_paths(FILE *out, const NativeCalls *calls) {
  const ZxProgram *p = calls->program;
  StorageTargets *targets = calls->storage;
  uint32_t count = 0;
  /* A path can queue the paths it runs. */
  for (; count < targets->count; ++count) {
    uint32_t id = targets->ids[count];
    StoragePlan plan;
    if (!plan_storage(calls, p->functions + id, &plan)) {
      zx_error("native storage plan changed");
    }
    emit_storage_path(out, calls, id, &plan);
  }
  for (uint32_t i = 0; i < count; ++i) {
    targets->paths[targets->ids[i]].state = STORAGE_READY;
  }
  targets->count = 0;
  return count != 0;
}

/* Run a path with the caller's live registers. The result is the last write, so
 * it may alias any input. */
static void run_path(Emitter *e, uint32_t pc, uint32_t target, const char *admission,
                     uint32_t count, const uint32_t *a) {
  FILE *out = e->out;
  uint32_t arguments = e->calls->storage->paths[target].arguments;
  address(out, pc, "result", a[0]);
  for (uint32_t n = 0; n < arguments && n < count; ++n) {
    fprintf(out, "  %%arg%u_%u = getelementptr %%Value, ptr %%regs, i32 %u\n", pc, n,
            a[n + 2]);
  }
  fprintf(out,
          "  %%hit%u = call i1 @storage_zx_%u(ptr %%ctx, i32 %s, ptr %%who%u, ptr "
          "%%result%u",
          pc, target, admission, pc, pc);
  for (uint32_t n = 0; n < arguments; ++n) {
    if (n < count) {
      fprintf(out, ", ptr %%arg%u_%u", pc, n);
    } else {
      fputs(", ptr @zx_undefined", out);
    }
  }
  fputs(")\n", out);
}

static void storage_call(Emitter *e, uint32_t pc, const ZxInstruction *op) {
  uint32_t target = storage_callee(e->calls, e->f, pc) - 1;
  if (!use_storage_path(e->calls, target)) {
    zx_error("native storage plan changed");
  }
  FILE *out = e->out;
  char text[64];
  const char *runtime = runtime_operand(out, e->calls, target, pc * 3, text);
  address(out, pc, "who", op->args[1]);
  fprintf(out,
          "  %%match%u = call i32 @zx_closure_runs(ptr %%who%u, i32 %s)\n"
          "  %%live%u = icmp ne i32 %%match%u, 0\n"
          "  br i1 %%live%u, label %%try%u, label %%reject\ntry%u:\n",
          pc, pc, runtime, pc, pc, pc, pc, pc);
  run_path(e, pc, target, "-1", op->count - 2, op->args);
  fprintf(out, "  br i1 %%hit%u, label %%ran%u, label %%reject\nran%u:\n", pc, pc, pc);
}

/* On a miss the original call polls and rechecks the target before
 * constructing its managed argument buffer. */
static int try_path(Emitter *e, uint32_t pc, uint32_t target, const char *check,
                    uint32_t count, const uint32_t *a) {
  const NativeCalls *calls = e->calls;
  if (!calls || !calls->storage || count < calls->program->functions[target].arity ||
      !use_storage_path(calls, target)) {
    return 0;
  }
  FILE *out = e->out;
  char text[64];
  const char *runtime = runtime_operand(out, calls, target, pc * 3, text);
  address(out, pc, "who", a[1]);
  fprintf(out,
          "  %%match%u = call i32 @%s(ptr %%who%u, i32 %s)\n"
          "  %%live%u = icmp ne i32 %%match%u, 0\n"
          "  br i1 %%live%u, label %%try%u, label %%orig%u, !prof !8\ntry%u:\n",
          pc, check, pc, runtime, pc, pc, pc, pc, pc, pc);
  run_path(e, pc, target, runtime, count, a);
  fprintf(out, "  br i1 %%hit%u, label %%c%u_done, label %%orig%u, !prof !8\norig%u:\n",
          pc, pc, pc, pc);
  return 1;
}

static void try_storage_call(Emitter *e, uint32_t pc, uint32_t target, uint32_t count,
                             const uint32_t *a) {
  try_path(e, pc, target, "zx_closure_is", count, a);
}

static int try_member_call(Emitter *e, uint32_t pc, uint32_t target, uint32_t count,
                           const uint32_t *a) {
  return try_path(e, pc, target, "zx_closure_runs", count, a);
}
