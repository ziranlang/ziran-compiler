/* A frameless path executes a bounded part of a synchronous body.
 * Before admission it can only read live values, make new strings and write
 * private registers. It may run other paths that write nothing at all.
 * Any missing guard goes back to the original call with its inputs intact.
 * A loop gives up after a fixed number of turns, so the managed body polls.
 * A body with a loop can give up after much work, which then runs again. It
 * leaves the next calls to the managed body before it tries once more.
 * Captured variables it assigns are written back once, after admission. The
 * only other permitted heap write immediately precedes a proven return.
 * Allocation never collects, so private registers need no roots. */
enum {
  STORAGE_LIMIT = 448,
  STORAGE_REGISTERS = 96,
  STORAGE_HEIGHT = 8,
  STORAGE_ARGUMENTS = 8,
  STORAGE_CELLS = 64,
  STORAGE_TURNS = 4096,
  STORAGE_SKIPS = 64,
  CAN_RETURN = 1,
  CAN_READ = 2
};

typedef struct {
  unsigned char viable[STORAGE_LIMIT + 1];
  unsigned char width[STORAGE_LIMIT];
  unsigned char entry[STORAGE_LIMIT + 1];
  uint32_t end, arguments;
  uint64_t cells; /* The captured variables it assigns. */
  int writes, reads_cells, loops;
  unsigned height; /* Calls deep, itself included. */
} StoragePlan;

/* Cache eligibility once per program. Queue only referenced paths, once
 * per consuming LLVM unit. No module scans the whole program for its calls. */
enum { STORAGE_UNKNOWN, STORAGE_REJECTED, STORAGE_READY, STORAGE_QUEUED };

enum { PATH_WRITES = 1, PATH_BOUND = 2, PATH_READS_CELLS = 4, LOOPS_BOUND = 8 };

typedef struct {
  unsigned char state, flags, arguments, height;
  uint32_t order; /* When its plan finished. A path runs only earlier ones. */
} StoragePath;

typedef struct StorageTargets {
  StoragePath *paths;
  uint32_t *ids, count, finished;
  uint32_t *members; /* Per string constant: the one function stored by it, plus one. */
  uint32_t *cells;   /* The same for each function's locals and captures. */
  size_t *cell_base;
  unsigned char *loops; /* Functions whose loops are queued or written. */
  uint32_t *loop_ids, loop_count;
  struct StorageCall *calls; /* Guarded calls this unit still has to write. */
  uint32_t call_count, call_capacity;
  /* Per string constant: the functions stored by it that take a receiver. */
  struct MethodTargets *methods;
  /* The functions that calls pass for each parameter of each function. */
  struct MethodTargets *passed;
  size_t *passed_base;
  unsigned char
      *callbacks;          /* Functions given to a method that calls them repeatedly. */
  struct FastLeaf *leaves; /* Per function, see fast_calls.h. */
  uint32_t *leaf_ids, leaf_count, leaf_finished;
  int helpers; /* A number function of this unit has a fast loop. */
} StorageTargets;

enum { METHOD_TARGETS = 4 };

/* Each plus one. More than there is room for predict nothing. */
typedef struct MethodTargets {
  uint32_t id[METHOD_TARGETS];
  int many;
} MethodTargets;

enum { CALL_OPERANDS = 12 };

/* One kind of guarded call: its predicted function, the number of operands, whether
 * the closure or only its code has to match, and what each operand's words name: a
 * register, a string, a number, or a register to keep a global slot in. */
typedef struct StorageCall {
  uint32_t target, words, any_closure;
  char kinds[CALL_OPERANDS + 1];
} StorageCall;

static int pure_path(const NativeCalls *calls, uint32_t user, uint32_t id);

/* The string constant a register holds at PC, plus one. */
static uint32_t storage_text(const ZxFunction *f, uint32_t pc, uint32_t reg) {
  for (uint32_t i = pc, seen = 0; i-- && seen < 32; ++seen) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_RETURN) {
      break;
    }
    if (op->op == ZX_OP_LINE || op->op == ZX_OP_BRANCH || !op->count ||
        op->args[0] != reg) {
      continue;
    }
    if (op->op == ZX_OP_MOVE) {
      reg = op->args[1];
      continue;
    }
    return op->op == ZX_OP_STRING ? op->args[1] + 1 : 0;
  }
  return 0;
}

/* The function a register holds at PC, plus one. A straight look back is enough
 * to choose it, because the path checks the live callee. HOME is F as the program
 * has it. */
static uint32_t storage_target(const NativeCalls *calls, const ZxFunction *home,
                               const ZxFunction *f, uint32_t pc, uint32_t reg) {
  for (uint32_t i = pc, seen = 0; i-- && seen < 32; ++seen) {
    const ZxInstruction *op = f->code + i;
    const uint32_t *a = op->args;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_RETURN) {
      break;
    }
    if (op->op == ZX_OP_LINE || op->op == ZX_OP_BRANCH || !op->count || a[0] != reg) {
      continue;
    }
    if (op->op == ZX_OP_MOVE) {
      reg = a[1];
      continue;
    }
    if (op->op == ZX_OP_CALL || op->op == ZX_OP_GET) {
      uint32_t target = 0;
      for (uint32_t j = 2; j < op->count && !target; ++j) {
        target = member_target(calls, storage_text(f, i, a[j]));
      }
      return target;
    }
    return op->op == ZX_OP_GLOBAL_GET    ? binding_target(calls, a[1], a[2])
           : op->op == ZX_OP_CAPTURE_GET ? capture_target(calls, home, a[1])
                                         : 0;
  }
  return 0;
}

static uint32_t storage_callee(const NativeCalls *calls, const ZxFunction *f,
                               uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  if (op->op == ZX_OP_DIRECT) {
    return op->args[1] < calls->program->function_count &&
                   !calls->program->functions[op->args[1]].captures
               ? op->args[1] + 1
               : 0;
  }
  return storage_target(calls, f, f, pc, f->code[pc].args[1]);
}

static int stores_cells(const ZxFunction *f, uint32_t end) {
  for (uint32_t i = 0; i < end; ++i) {
    if (f->code[i].op == ZX_OP_CAPTURE_SET) {
      return 1;
    }
  }
  return 0;
}

/* Only a fully consumed builtin can disappear. No call may observe a different
 * callee, including on a jump directly into the argument move or call. */
static unsigned storage_builtin(const ZxFunction *f, uint32_t pc, uint32_t end) {
  const ZxInstruction *op = f->code + pc;
  uint32_t reg = op->args[0], kind = op->args[1];
  int same = kind == ZX_BUILTIN_SAME_VALUE || kind == ZX_BUILTIN_UNIT_AT;
  unsigned count = kind == ZX_BUILTIN_UNITS ? 5 : same ? 4 : 3;
  same |= kind == ZX_BUILTIN_UNITS;
  if (pc + 1 >= end ||
      (!same && kind != ZX_BUILTIN_RESULT_TYPE && kind != ZX_BUILTIN_VALUE_TYPE &&
       kind != ZX_BUILTIN_IS_BYTES && kind != ZX_BUILTIN_IS_CLOSURE &&
       kind != ZX_BUILTIN_LENGTH_OF)) {
    return 0;
  }
  /* One argument can be copied into place between the two. */
  unsigned at = op[1].op == ZX_OP_MOVE && op[1].args[0] != reg &&
                        op[1].args[1] != reg && pc + 2 < end
                    ? 2
                    : 1;
  const ZxInstruction *call = op + at;
  if (call->op != ZX_OP_CALL || call->count != count || call->args[1] != reg ||
      (call->args[0] != reg && !register_dead_after(f, pc + at + 1, reg))) {
    return 0;
  }
  int copied = at == 1;
  for (unsigned n = 2; n < count; ++n) {
    if (call->args[n] == reg) {
      return 0;
    }
    copied |= reads_copy(op + 1, call->args[n]);
  }
  if (!copied) {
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
  case ZX_OP_ARITH:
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
  case ZX_OP_I32_ARGUMENT:
    return a[1] < STORAGE_ARGUMENTS;
  case ZX_OP_STRING:
    return a[1] < p->string_count;
  case ZX_OP_CAPTURE_GET:
    return a[1] < f->captures;
  case ZX_OP_CALL:
  case ZX_OP_DIRECT: {
    uint32_t target = storage_callee(calls, f, pc);
    /* A called path must not read a variable this one has yet to write back. */
    return target && op->count - 2 >= p->functions[target - 1].arity &&
           pure_path(calls, (uint32_t)(f - p->functions), target - 1) &&
           (!(calls->storage->paths[target - 1].flags & PATH_READS_CELLS) ||
            !stores_cells(f, end));
  }
  case ZX_OP_GLOBAL_GET:
    return a[1] < p->module_count && a[2] < p->modules[a[1]].slots;
  case ZX_OP_UNARY:
    return a[1] <= 3;
  case ZX_OP_TYPED:
    return a[1] == ZX01_F64 && ZX01_FLOAT_UNARY(a[2]);
  case ZX_OP_TYPED_UNBOX:
    return a[1] == ZX01_F64 || a[1] == ZX01_BOOL;
  case ZX_OP_CAPTURE_SET:
    return a[0] < f->captures && a[0] < STORAGE_CELLS;
  case ZX_OP_BUILTIN: {
    unsigned width = storage_builtin(f, pc, end);
    /* Only a predicted function has a known declared result. */
    return a[1] != ZX_BUILTIN_RESULT_TYPE || !width ||
                   storage_target(calls, f, f, pc, f->code[pc + width - 1].args[2])
               ? width
               : 0;
  }
  default:
    return 0;
  }
}

static unsigned storage_edge(const StoragePlan *plan, uint32_t pc, uint32_t to) {
  (void)pc;
  return to < plan->end ? plan->viable[to] : 0;
}

static int plan_storage(const NativeCalls *calls, const ZxFunction *f,
                        StoragePlan *plan) {
  if (!f->decoded || !f->code || !f->length || f->arity > STORAGE_ARGUMENTS ||
      f->result == ZX_RESULT_ASYNC || f->result == ZX_VOID ||
      f->registers > STORAGE_REGISTERS) {
    return 0;
  }
  memset(plan, 0, sizeof *plan);
  plan->arguments = f->arity;
  plan->height = 1;
  plan->end = f->length < STORAGE_LIMIT ? f->length : STORAGE_LIMIT;
  for (uint32_t i = plan->end; i--;) {
    const ZxInstruction *op = f->code + i;
    plan->width[i] = storage_width(calls, f, i, plan->end);
    if (!plan->width[i]) {
      continue;
    }
    if (op->op == ZX_OP_CALL || op->op == ZX_OP_DIRECT) {
      const StoragePath *path = calls->storage->paths + storage_callee(calls, f, i) - 1;
      plan->height = path->height >= plan->height ? path->height + 1u : plan->height;
      plan->reads_cells |= path->flags & PATH_READS_CELLS;
    }
    plan->reads_cells |= op->op == ZX_OP_CAPTURE_GET;
    if (op->op == ZX_OP_CAPTURE_SET) {
      plan->cells |= UINT64_C(1) << op->args[0];
      plan->writes = 1;
    }
    plan->writes |= op->op == ZX_OP_SET;
    if ((op->op == ZX_OP_ARGUMENT || op->op == ZX_OP_I32_ARGUMENT) &&
        op->args[1] >= plan->arguments) {
      plan->arguments = op->args[1] + 1;
    }
  }
  /* A loop's end learns that its start can return only after a whole pass. */
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t i = plan->end; i--;) {
      const ZxInstruction *op = f->code + i;
      unsigned width = plan->width[i];
      if (!width) {
        continue;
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
      changed |= plan->viable[i] != viable;
      plan->viable[i] = viable;
    }
  }
  /* A pure leaf gains as much as one that reads storage: neither needs a frame. */
  if (!plan->viable[0] || plan->height > STORAGE_HEIGHT) {
    return 0;
  }
  /* Mark actual block entries. A CALL reached without the matching BUILTIN
   * has width zero and cannot become an entry. */
  plan->entry[0] = 1;
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t start = 0; start < plan->end; ++start) {
      if (!plan->entry[start]) {
        continue;
      }
      for (uint32_t i = start;;) {
        const ZxInstruction *op = f->code + i;
        if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP) {
          uint32_t to = op->args[op->op == ZX_OP_BRANCH];
          if (storage_edge(plan, i, to)) {
            again |= to <= start && !plan->entry[to];
            plan->loops |= to <= i;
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
  }
  return 1;
}

static void storage_get(Emitter *e, uint32_t i, const uint32_t *a) {
  FILE *out = e->out;
  address(e, i, "base", a[1]);
  address(e, i, "key", a[2]);
  address(e, i, "d", a[0]);
  fprintf(out,
          "  %%slot%u = call ptr @zx_dense_slot(ptr %%base%u, ptr %%key%u, i1 false)\n"
          "  %%ok%u = icmp ne ptr %%slot%u, null\n"
          "  br i1 %%ok%u, label %%hit%u, label %%typed%u\nhit%u:\n"
          "  call void @zx_value_copy(ptr %%d%u, ptr %%slot%u)\n"
          "  br label %%held%u\ntyped%u:\n"
          "  %%element%u = call i1 @zx_read_element(ptr %%base%u, ptr %%key%u, ptr "
          "%%d%u, i1 false)\n"
          "  br i1 %%element%u, label %%held%u, label %%reject\nheld%u:\n",
          i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i);
  clear_fact(e, a[0]);
}

/* One code unit of a string at an exact index inside it. */
static void storage_unit(Emitter *e, uint32_t i, const uint32_t *a) {
  FILE *out = e->out;
  address(e, i, "base", a[2]);
  address(e, i, "key", a[3]);
  address(e, i, "d", a[0]);
  fprintf(out,
          "  %%unit%u = call i32 @zx_string_unit(ptr %%base%u, ptr %%key%u)\n"
          "  %%ok%u = icmp sge i32 %%unit%u, 0\n"
          "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n"
          "  %%code%u = uitofp i32 %%unit%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %%code%u, ptr %%dx%u\n",
          i, i, i, i, i, i, i, i, i, i, i, i, ZX_NUMBER, i, i, i);
  clear_fact(e, a[0]);
  e->facts[a[0]] = (RegFact){.known = 1, .tag = ZX_NUMBER};
}

/* A run of code units. The runtime refuses operands of any other type. */
static void storage_units(Emitter *e, uint32_t i, const uint32_t *a) {
  FILE *out = e->out;
  static const char *const names[] = {"base", "from", "size"};
  for (uint32_t n = 0; n < 3; ++n) {
    fprintf(out,
            "  %%%s%u = getelementptr %%Value, ptr %%pass, i32 %u\n"
            "  %%unit%u_%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
            "  call void @zx_value_copy(ptr %%%s%u, ptr %%unit%u_%u)\n",
            names[n], i, n, i, n, a[n + 2], names[n], i, i, n);
  }
  fprintf(out, "  %%d%u = getelementptr %%Value, ptr %%pass, i32 3\n", i);
  fprintf(out,
          "  %%made%u = call i32 @zx_ir_units(ptr %%ctx, ptr %%d%u, ptr %%base%u, ptr "
          "%%from%u, ptr %%size%u)\n"
          "  %%ok%u = icmp ne i32 %%made%u, 0\n"
          "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n",
          i, i, i, i, i, i, i, i, i, i);
  address(e, i, "kept", a[0]);
  fprintf(out, "  call void @zx_value_copy(ptr %%kept%u, ptr %%d%u)\n", i, i);
  clear_fact(e, a[0]);
}

/* The declared result of the predicted function, once the register holds it. */
static void storage_result_type(Emitter *e, uint32_t i, const uint32_t *a,
                                uint32_t target) {
  FILE *out = e->out;
  char text[64];
  const char *runtime = runtime_operand(out, e->calls, target, i * 3 + 1, text);
  address(e, i, "a", a[2]);
  address(e, i, "d", a[0]);
  fprintf(out,
          "  %%same%u = call i32 @zx_closure_runs(ptr %%a%u, i32 %s)\n"
          "  %%ok%u = icmp ne i32 %%same%u, 0\n"
          "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %u.0, ptr %%dx%u\n",
          i, i, runtime, i, i, i, i, i, i, i, ZX_NUMBER, i,
          e->calls->program->functions[target].result, i);
  clear_fact(e, a[0]);
  e->facts[a[0]] = (RegFact){.known = 1, .tag = ZX_NUMBER};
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
  address(e, i, "d", a[0]);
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
    address(e, i, "d", a[0]);
    fprintf(out, "  call void @zx_value_copy(ptr %%d%u, ptr %%arg%u)\n", i, a[1]);
    clear_fact(e, a[0]);
    if (a[1] < e->f->arity && e->f->parameters[a[1]] != 255) {
      e->facts[a[0]] = (RegFact){.known = 1, .tag = e->f->parameters[a[1]]};
    }
    break;
  case ZX_OP_I32_ARGUMENT:
    /* The normal call reports a number that is no 32-bit integer. */
    address(e, i, "d", a[0]);
    fprintf(out,
            "  %%tag%u = load i32, ptr %%arg%u\n"
            "  %%num%u = icmp eq i32 %%tag%u, %u\n"
            "  br i1 %%num%u, label %%numeric%u, label %%reject\nnumeric%u:\n"
            "  %%ax%u = getelementptr %%Value, ptr %%arg%u, i32 0, i32 1\n"
            "  %%whole%u = load double, ptr %%ax%u\n"
            "  %%low%u = fcmp oge double %%whole%u, 0.0\n"
            "  %%high%u = fcmp ole double %%whole%u, 4294967295.0\n"
            "  %%range%u = and i1 %%low%u, %%high%u\n"
            "  br i1 %%range%u, label %%ranged%u, label %%reject\nranged%u:\n"
            "  %%word%u = fptoui double %%whole%u to i32\n"
            "  %%back_%u = uitofp i32 %%word%u to double\n"
            "  %%exact%u = fcmp oeq double %%back_%u, %%whole%u\n"
            "  br i1 %%exact%u, label %%held%u, label %%reject\nheld%u:\n"
            "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  store i32 %u, ptr %%d%u\n  store double %%back_%u, ptr %%dx%u\n",
            i, a[1], i, i, ZX_NUMBER, i, i, i, i, a[1], i, i, i, i, i, i, i, i, i, i, i,
            i, i, i, i, i, i, i, i, i, i, i, i, i, ZX_NUMBER, i, i, i);
    clear_fact(e, a[0]);
    e->facts[a[0]] = (RegFact){.known = 1, .tag = ZX_NUMBER};
    break;
  case ZX_OP_STRING:
    address(e, i, "d", a[0]);
    fprintf(out, "  call void @zx_load_string(ptr %%ctx, ptr %%d%u, ", i);
    index_operand(e, a + 1, 1);
    fputs(")\n", out);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_CAPTURE_SET:
    address(e, i, "a", a[1]);
    fprintf(out, "  call void @zx_value_copy(ptr %%var%u, ptr %%a%u)\n", a[0], i);
    break;
  case ZX_OP_CAPTURE_GET:
    address(e, i, "d", a[0]);
    if (a[1] < STORAGE_CELLS && (e->path_cells >> a[1] & 1)) {
      fprintf(out, "  call void @zx_value_copy(ptr %%d%u, ptr %%var%u)\n", i, a[1]);
      clear_fact(e, a[0]);
      break;
    }
    fprintf(out, "  %%cell%u = call i1 @zx_read_capture(ptr %%callee, ptr %%d%u, ", i,
            i);
    index_operand(e, a, 2);
    fprintf(out, ")\n  br i1 %%cell%u, label %%held%u, label %%reject\nheld%u:\n", i, i,
            i);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    storage_call(e, i, op);
    clear_fact(e, a[0]);
    break;
  case ZX_OP_MOVE:
    copy_register(e, i, a[0], a[1]);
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
    int query = call->count == 3 && a[1] != ZX_BUILTIN_RESULT_TYPE &&
                a[1] != ZX_BUILTIN_LENGTH_OF;
    query |= a[1] == ZX_BUILTIN_SAME_VALUE || a[1] == ZX_BUILTIN_LENGTH_OF;
    if (width == 3 && !query) {
      copy_register(e, i + 1, op[1].args[0], op[1].args[1]);
      e->facts[op[1].args[0]] = get_fact(e, op[1].args[1]);
    }
    if (a[1] == ZX_BUILTIN_SAME_VALUE) {
      same_value_call(e, op, call, i, 1);
    } else if (a[1] == ZX_BUILTIN_UNIT_AT) {
      storage_unit(e, i, call->args);
    } else if (a[1] == ZX_BUILTIN_UNITS) {
      storage_units(e, i, call->args);
    } else if (a[1] == ZX_BUILTIN_RESULT_TYPE) {
      storage_result_type(e, i, call->args,
                          storage_target(e->calls, e->f, e->f, i, call->args[2]) - 1);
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
    clear_registers(e, op, i, NULL);
    break;
  case ZX_OP_TYPED_SELECT:
    typed_select_op(e, op, i);
    break;
  case ZX_OP_TYPED:
    typed_arithmetic(e, op, i);
    break;
  case ZX_OP_TYPED_CONVERT:
    typed_convert_op(e, op, i);
    break;
  case ZX_OP_I32:
    i32_op(e, op, i);
    break;
  case ZX_OP_ARITH:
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
  if (to <= i && storage_edge(plan, i, to)) {
    fprintf(out, "label %%back%u", i);
  } else if (storage_edge(plan, i, to)) {
    fprintf(out, "label %%L%u", to);
  } else {
    fputs("label %reject", out);
  }
}

/* Count one turn of a loop, then go back to its start. */
static void storage_backedge(FILE *out, uint32_t i, uint32_t to) {
  fprintf(out,
          "back%u:\n"
          "  %%turns%u = load i32, ptr %%fuel\n"
          "  %%left%u = sub i32 %%turns%u, 1\n"
          "  store i32 %%left%u, ptr %%fuel\n"
          "  %%more%u = icmp ne i32 %%left%u, 0\n"
          "  br i1 %%more%u, label %%L%u, label %%reject\n",
          i, i, i, i, i, i, i, i, to);
}

/* The leaf guard checks stack space, depth, profiling and collection debt.
 * It counts the entry only after the last guard has passed. A miss takes
 * the caller's normal poll and rechecks the target before using its frame.
 * A path inside another path passes -1 and leaves the guard to the outer one. */
static void path_blocks(Emitter *e, const StoragePlan *plan) {
  FILE *out = e->out;
  for (uint32_t i = 0; i < plan->end; ++i) {
    if (!plan->entry[i]) {
      continue;
    }
    invalidate_all(e);
    fprintf(out, "L%u:\n", i);
    for (;;) {
      const ZxInstruction *op = e->f->code + i;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_RETURN || op->op == ZX_OP_SET) {
        int store = op->op == ZX_OP_SET;
        if (store) {
          address(e, i, "base", a[0]);
          address(e, i, "key", a[1]);
          address(e, i, "item", a[2]);
          fprintf(out,
                  "  %%slot%u = call ptr @zx_dense_slot(ptr %%base%u, ptr %%key%u, i1 "
                  "false)\n"
                  "  %%ok%u = icmp ne ptr %%slot%u, null\n"
                  "  br i1 %%ok%u, label %%hit%u, label %%reject\nhit%u:\n",
                  i, i, i, i, i, i, i, i);
        }
        address(e, i, "rv", op[plan->width[i] - 1].args[0]);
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
        for (uint32_t n = 0; n < STORAGE_CELLS; ++n) {
          if (plan->cells >> n & 1) {
            fprintf(out, "  call void @zx_value_copy(ptr %%place%u, ptr %%var%u)\n", n,
                    n);
          }
        }
        fprintf(out,
                "  call void @zx_value_copy(ptr %%out, ptr %%rv%u)\n"
                "  ret i1 true\n",
                i);
        break;
      }
      if (op->op == ZX_OP_BRANCH) {
        predicate(e, i, a[0]);
        fprintf(out, "  br i1 %%cond%u, ", i);
        storage_destination(out, plan, i, i + 1);
        fputs(", ", out);
        storage_destination(out, plan, i, a[1]);
        fputc('\n', out);
        if (a[1] <= i && storage_edge(plan, i, a[1])) {
          storage_backedge(out, i, a[1]);
        }
        break;
      }
      if (op->op == ZX_OP_JUMP) {
        if (a[0] <= i) {
          fprintf(out, "  br label %%back%u\n", i);
          storage_backedge(out, i, a[0]);
        } else {
          fprintf(out, "  br label %%L%u\n", a[0]);
        }
        break;
      }
      unsigned width = plan->width[i];
      storage_instruction(e, i, width);
      if (plan->entry[i + width]) {
        fprintf(out, "  br label %%L%u\n", i + width);
        break;
      }
      i += width;
    }
  }
}

/* Names every block of a path shares: its parameters, registers, loop budget
 * and captured variables. */
static int shared_name(const char *name, size_t length) {
  static const char *const names[] = {"ctx",  "target", "callee", "out",
                                      "regs", "fuel",   "reject", "pass"};
  static const char *const numbered[] = {"arg", "var", "place"};
  for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
    if (strlen(names[i]) == length && !memcmp(names[i], name, length)) {
      return 1;
    }
  }
  for (size_t i = 0; i < sizeof numbered / sizeof *numbered; ++i) {
    size_t at = strlen(numbered[i]);
    if (length > at && !memcmp(numbered[i], name, at)) {
      while (at < length && name[at] >= '0' && name[at] <= '9') {
        ++at;
      }
      return at == length;
    }
  }
  return 0;
}

static size_t name_length(const char *text) {
  return strspn(text,
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
}

/* Write one turn of a path's blocks. The first turn runs straight through and
 * its back edges enter the second copy, whose names end in ".r" and which holds
 * the loop. A loop that ends on its first turn then costs nothing extra. */
static void path_turn(FILE *out, const char *text, int again) {
  int back = 0;
  for (const char *at = text; *at;) {
    size_t length = 0;
    if (at == text || at[-1] == '\n') {
      length = name_length(at);
      if (length && at[length] == ':') {
        back = !strncmp(at, "back", 4);
        fprintf(out, "%.*s%s", (int)length, at, again ? ".r" : "");
        at += length;
        continue;
      }
    }
    if (*at != '%' || !(length = name_length(at + 1))) {
      fputc(*at++, out);
      continue;
    }
    const char *name = at + 1;
    int type = name[0] >= 'A' && name[0] <= 'Z' && !(name[1] >= '0' && name[1] <= '9');
    int repeat = again || (back && name[0] == 'L');
    fprintf(out, "%%%.*s%s", (int)length, name,
            repeat && !type && !shared_name(name, length) ? ".r" : "");
    at = name + length;
  }
}

static void looping_blocks(Emitter *e, const StoragePlan *plan) {
  FILE *out = e->out, *stream = host_tmpfile();
  if (!stream) {
    zx_error("cannot create a native code buffer");
  }
  e->out = stream;
  path_blocks(e, plan);
  e->out = out;
  long size = ftell(stream);
  char *text = size < 0 ? NULL : malloc((size_t)size + 1);
  rewind(stream);
  if (!text || fread(text, 1, (size_t)size, stream) != (size_t)size) {
    zx_error("cannot read a native code buffer");
  }
  fclose(stream);
  text[size] = 0;
  path_turn(out, text, 0);
  path_turn(out, text, 1);
  free(text);
}

static void emit_storage_path(FILE *out, const NativeCalls *calls, uint32_t id,
                              const StoragePlan *plan) {
  const ZxFunction *f = calls->program->functions + id;
  RegFact facts[STORAGE_REGISTERS];
  Emitter e = {.out = out,
               .calls = calls,
               .f = f,
               .id = id,
               .facts = facts,
               .storage_path = 1,
               .path_cells = plan->cells};
  if (plan->loops) {
    fprintf(out, "@path_skips%u = %s global i32 0\n", id, shared_linkage(calls));
  }
  fprintf(out,
          "define %s i1 @storage_zx_%u(ptr %%ctx, i32 %%target, ptr %%callee, "
          "ptr %%out",
          shared_linkage(calls), id);
  for (uint32_t n = 0; n < plan->arguments; ++n) {
    fprintf(out, ", ptr %%arg%u", n);
  }
  fprintf(out,
          ") {\nentry:\n  %%regs = alloca [%u x %%Value], align 16\n"
          "  store [%u x %%Value] zeroinitializer, ptr %%regs\n"
          "  %%pass = alloca [%u x %%Value], align 16\n"
          "  %%fuel = alloca i32\n  store i32 %u, ptr %%fuel\n",
          f->registers, f->registers, STORAGE_ARGUMENTS + 2, STORAGE_TURNS);
  for (uint32_t n = 0; n < STORAGE_CELLS; ++n) {
    if (plan->cells >> n & 1) {
      fprintf(out,
              "  %%var%u = alloca %%Value, align 16\n"
              "  %%place%u = call ptr @zx_capture_place(ptr %%callee, i32 %u)\n"
              "  %%bound%u = icmp ne ptr %%place%u, null\n"
              "  br i1 %%bound%u, label %%bind%u, label %%reject\nbind%u:\n"
              "  call void @zx_value_copy(ptr %%var%u, ptr %%place%u)\n",
              n, n, n, n, n, n, n, n, n, n);
    }
  }
  /* A declared parameter is checked once. The normal call reports a mismatch. */
  for (uint32_t n = 0; n < f->arity; ++n) {
    if (f->parameters[n] != 255) {
      fprintf(out,
              "  %%given%u = load i32, ptr %%arg%u\n"
              "  %%fits%u = icmp eq i32 %%given%u, %u\n"
              "  br i1 %%fits%u, label %%typed%u, label %%reject\ntyped%u:\n",
              n, n, n, n, f->parameters[n], n, n, n);
    }
  }
  if (plan->loops) {
    fprintf(out,
            "  %%skips = load atomic i32, ptr @path_skips%u monotonic, align 4\n"
            "  %%rest = icmp eq i32 %%skips, 0\n"
            "  br i1 %%rest, label %%L0, label %%skip\nskip:\n"
            "  %%fewer = sub i32 %%skips, 1\n"
            "  store atomic i32 %%fewer, ptr @path_skips%u monotonic, align 4\n"
            "  ret i1 false\nreject:\n"
            "  store atomic i32 %u, ptr @path_skips%u monotonic, align 4\n"
            "  ret i1 false\n",
            id, id, STORAGE_SKIPS, id);
  } else {
    fputs("  br label %L0\nreject:\n  ret i1 false\n", out);
  }
  if (plan->loops) {
    looping_blocks(&e, plan);
  } else {
    path_blocks(&e, plan);
  }
  fputs("}\n", out);
  emit_operands(&e);
  operands_dispose(&e.operands);
  operands_dispose(&e.indices);
}

static void storage_dispose(StorageTargets *targets) {
  free(targets->paths);
  free(targets->ids);
  free(targets->members);
  free(targets->cells);
  free(targets->cell_base);
  free(targets->loops);
  free(targets->loop_ids);
  free(targets->calls);
  free(targets->methods);
  free(targets->passed);
  free(targets->passed_base);
  free(targets->callbacks);
  free(targets->leaves);
  free(targets->leaf_ids);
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
      path->flags =
          (plan.writes ? PATH_WRITES : 0) | (plan.reads_cells ? PATH_READS_CELLS : 0);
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

static int bound_path(const NativeCalls *calls, uint32_t id, int loops) {
  int flag = loops ? LOOPS_BOUND : PATH_BOUND;
  int bound = calls->storage->paths[id].flags & flag;
  calls->storage->paths[id].flags |= (unsigned char)flag;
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

/* The function each captured variable holds, when its scope stores only one.
 * Like a member, this is a guess that every use checks. CELLS holds each
 * function's locals and then its captures, from CELL_BASE. */
static void cell_table(const NativeCalls *calls) {
  const ZxProgram *p = calls->program;
  StorageTargets *targets = calls->storage;
  size_t total = 0, most = 0;
  targets->cell_base =
      calloc((size_t)p->function_count + 1, sizeof *targets->cell_base);
  if (!targets->cell_base) {
    zx_error("out of memory");
  }
  for (uint32_t id = 0; id < p->function_count; id++) {
    const ZxFunction *f = p->functions + id;
    targets->cell_base[id] = total;
    total += (size_t)f->locals + f->captures;
    most = f->registers > most ? f->registers : most;
  }
  targets->cells = calloc(total + 1, sizeof *targets->cells);
  uint32_t *made = calloc(most + 1, sizeof *made);
  size_t *cell = calloc(most + 1, sizeof *cell);
  if (!targets->cells || !made || !cell) {
    zx_error("out of memory");
  }
  /* A variable can pass through several functions before its user. */
  for (int pass = 0; pass < 3; pass++) {
    for (uint32_t id = 0; id < p->function_count; id++) {
      const ZxFunction *f = p->functions + id;
      size_t base = targets->cell_base[id];
      memset(made, 0, f->registers * sizeof *made);
      memset(cell, 0, f->registers * sizeof *cell);
      for (uint32_t pc = 0; pc < f->length; pc++) {
        const ZxInstruction *op = f->code + pc;
        const uint32_t *a = op->args;
        if (op->op == ZX_OP_LOCAL_NEW || op->op == ZX_OP_LOCAL_SET) {
          if (a[0] < f->locals && a[1] < f->registers && made[a[1]]) {
            member_store(targets->cells + base + a[0], made[a[1]]);
          }
          continue;
        }
        if (!op->count || a[0] >= f->registers || op->op == ZX_OP_LINE ||
            op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
          continue;
        }
        uint32_t target = 0;
        size_t from = 0;
        if (op->op == ZX_OP_CLOSURE && a[1] < p->function_count) {
          const ZxFunction *made_function = p->functions + a[1];
          size_t inner = targets->cell_base[a[1]] + made_function->locals;
          for (uint32_t j = 2; j < op->count && j - 2 < made_function->captures; j++) {
            size_t source = a[j] < f->registers ? cell[a[j]] : 0;
            if (source && targets->cells[source - 1]) {
              member_store(targets->cells + inner + j - 2, targets->cells[source - 1]);
            }
          }
          target = a[1] + 1;
        } else if (op->op == ZX_OP_MOVE && a[1] < f->registers) {
          target = made[a[1]];
          from = cell[a[1]];
        } else if (op->op == ZX_OP_CELL_LOCAL && a[1] < f->locals) {
          from = base + a[1] + 1;
        } else if (op->op == ZX_OP_CELL_CAPTURE && a[1] < f->captures) {
          from = base + f->locals + a[1] + 1;
        }
        made[a[0]] = target;
        cell[a[0]] = from;
      }
    }
  }
  free(made);
  free(cell);
}

static uint32_t cell_target(const NativeCalls *calls, const ZxFunction *f, size_t at) {
  if (!calls || !calls->storage) {
    return 0;
  }
  if (!calls->storage->cells) {
    cell_table(calls);
  }
  size_t base = calls->storage->cell_base[f - calls->program->functions];
  uint32_t target = calls->storage->cells[base + at];
  return target == UINT32_MAX ? 0 : target;
}

static uint32_t capture_target(const NativeCalls *calls, const ZxFunction *f,
                               uint32_t capture) {
  return capture < f->captures ? cell_target(calls, f, (size_t)f->locals + capture) : 0;
}

static uint32_t local_target(const NativeCalls *calls, const ZxFunction *f,
                             uint32_t local) {
  return local < f->locals ? cell_target(calls, f, local) : 0;
}

/* A method of a class has the receiver as its first parameter. It goes into the
 * class inside a wrapper that hands the receiver over. */
static void method_store(MethodTargets *method, uint32_t target) {
  for (int i = 0; i < METHOD_TARGETS; i++) {
    if (!method->id[i] || method->id[i] == target) {
      method->id[i] = target;
      return;
    }
  }
  method->many = 1;
}

/* Whether text TEXT is NAME. */
static int native_name(const ZxProgram *p, uint32_t text, const char *name) {
  const ZxHeap *heap = p->strings[text].heap;
  size_t n = strlen(name);
  if (heap->length != n) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    if (heap->text[i] != (unsigned char)name[i]) {
      return 0;
    }
  }
  return 1;
}

/* Whether a method called NAME calls its first argument once for each item. */
static int repeats(const ZxProgram *p, uint32_t name) {
  static const char *const names[] = {
      "sort", "toSorted", "map",  "filter",    "reduce",   "reduceRight",   "forEach",
      "some", "every",    "find", "findIndex", "findLast", "findLastIndex", "flatMap"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (native_name(p, name, names[i])) {
      return 1;
    }
  }
  return 0;
}

static uint32_t *member_table(const NativeCalls *calls) {
  const ZxProgram *p = calls->program;
  uint32_t *members = calloc((size_t)p->string_count + 1, sizeof *members);
  MethodTargets *methods = calloc((size_t)p->string_count + 1, sizeof *methods);
  size_t *base = calloc((size_t)p->function_count + 1, sizeof *base);
  for (uint32_t id = 0; base && id < p->function_count; id++) {
    base[id + 1] = base[id] + p->functions[id].arity;
  }
  MethodTargets *passed =
      base ? calloc(base[p->function_count] + 1, sizeof *passed) : 0;
  unsigned char *callbacks = calloc((size_t)p->function_count + 1, 1);
  /* Per register: a function, the text it has for a name, a wrapped function,
     and the builtin function it holds. */
  uint32_t *made = NULL, *text = NULL, *wrapped = NULL, *builtin = NULL;
  size_t capacity = 0;
  for (uint32_t id = 0; id < p->function_count; id++) {
    const ZxFunction *f = p->functions + id;
    if (f->registers > capacity) {
      capacity = f->registers;
      made = realloc(made, capacity * sizeof *made);
      text = realloc(text, capacity * sizeof *text);
      wrapped = realloc(wrapped, capacity * sizeof *wrapped);
      builtin = realloc(builtin, capacity * sizeof *builtin);
    }
    if (!members || !methods || !passed || !callbacks ||
        (capacity && (!made || !text || !wrapped || !builtin))) {
      zx_error("out of memory");
    }
    if (f->registers) {
      memset(made, 0, f->registers * sizeof *made);
      memset(text, 0, f->registers * sizeof *text);
      memset(wrapped, 0, f->registers * sizeof *wrapped);
      memset(builtin, 0, f->registers * sizeof *builtin);
    }
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      const uint32_t *a = op->args;
      if (op->op == ZX_OP_SET || op->op == ZX_OP_CALL || op->op == ZX_OP_DIRECT) {
        uint32_t target = 0, first = op->op == ZX_OP_SET ? 0 : 2;
        for (uint32_t i = first; i < op->count && !target; i++) {
          target = a[i] < f->registers ? made[a[i]] : 0;
        }
        for (uint32_t i = first; i < op->count && target; i++) {
          if (a[i] < f->registers && text[a[i]]) {
            member_store(members + text[a[i]] - 1, target);
          }
        }
        uint32_t method = 0;
        for (uint32_t i = first; i < op->count && !method; i++) {
          method = a[i] < f->registers ? wrapped[a[i]] : 0;
        }
        for (uint32_t i = first; i < op->count && method; i++) {
          if (a[i] < f->registers && text[a[i]]) {
            method_store(methods + text[a[i]] - 1, method);
          }
        }
        if (op->op == ZX_OP_SET) {
          continue;
        }
        uint32_t callee = op->op == ZX_OP_DIRECT ? a[1] + 1
                          : a[1] < f->registers  ? made[a[1]]
                                                 : 0;
        for (uint32_t k = 0; callee && k < p->functions[callee - 1].arity; k++) {
          target = k + 2 < op->count && a[k + 2] < f->registers ? made[a[k + 2]] : 0;
          if (target) {
            method_store(passed + base[callee - 1] + k, target);
          }
        }
      }
      if (op->op == ZX_OP_METHOD && op->count > 3 && a[3] < f->registers &&
          made[a[3]] && repeats(p, a[2])) {
        callbacks[made[a[3]] - 1] = 1;
      }
      if (!op->count || a[0] >= f->registers || op->op == ZX_OP_LINE ||
          op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
        continue;
      }
      int move = op->op == ZX_OP_MOVE && a[1] < f->registers;
      uint32_t target = move                         ? made[a[1]]
                        : op->op == ZX_OP_CLOSURE    ? call_target(calls, a[1])
                        : op->op == ZX_OP_GLOBAL_GET ? binding_target(calls, a[1], a[2])
                                                     : 0;
      uint32_t name = move ? text[a[1]] : op->op == ZX_OP_STRING ? a[1] + 1 : 0;
      uint32_t method = move ? wrapped[a[1]] : 0;
      if (op->op == ZX_OP_CALL && op->count > 2 && a[1] < f->registers &&
          a[2] < f->registers && builtin[a[1]] == ZX_BUILTIN_FUNCTION_WRAP + 1) {
        method = made[a[2]];
      }
      /* A descriptor holds it as its value. */
      for (uint32_t i = 2; op->op == ZX_OP_OBJECT && i < op->count && !method; i += 2) {
        method = a[i] < f->registers ? wrapped[a[i]] : 0;
      }
      builtin[a[0]] = op->op == ZX_OP_BUILTIN ? a[1] + 1 : move ? builtin[a[1]] : 0;
      made[a[0]] = target;
      text[a[0]] = name;
      wrapped[a[0]] = method;
    }
  }
  free(made);
  free(text);
  free(wrapped);
  free(builtin);
  calls->storage->methods = methods;
  calls->storage->passed = passed;
  calls->storage->passed_base = base;
  calls->storage->callbacks = callbacks;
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

/* The functions that a method called by this text may be. */
static const MethodTargets *method_targets(const NativeCalls *calls, uint32_t text) {
  if (!calls->storage->members) {
    calls->storage->members = member_table(calls);
  }
  return calls->storage->methods + text;
}

/* The functions that calls of function ID pass for its parameter K. */
static const MethodTargets *passed_targets(const NativeCalls *calls, uint32_t id,
                                           uint32_t k) {
  if (!calls->storage->members) {
    calls->storage->members = member_table(calls);
  }
  return calls->storage->passed + calls->storage->passed_base[id] + k;
}

static void emit_loops(FILE *out, const NativeCalls *calls, uint32_t id);
static uint32_t emit_leaves(FILE *out, const NativeCalls *calls);
static void emit_storage_call(FILE *out, const NativeCalls *calls, StorageCall call);

static int emit_storage_paths(FILE *out, const NativeCalls *calls) {
  const ZxProgram *p = calls->program;
  StorageTargets *targets = calls->storage;
  uint32_t count = 0, loops = targets->loop_count;
  for (uint32_t i = 0; i < loops; i++) {
    emit_loops(out, calls, targets->loop_ids[i]);
    targets->loops[targets->loop_ids[i]] = 0;
  }
  targets->loop_count = 0;
  for (uint32_t i = 0; i < targets->call_count; i++) {
    emit_storage_call(out, calls, targets->calls[i]);
  }
  targets->call_count = 0;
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
  int helpers = targets->helpers;
  targets->helpers = 0;
  return (emit_leaves(out, calls) > 0) | (count || loops || helpers);
}

/* Run a path with the caller's live registers. The result is the last write, so
 * it may alias any input. */
static void run_path(Emitter *e, uint32_t pc, uint32_t target, const char *admission,
                     uint32_t count, const uint32_t *a) {
  FILE *out = e->out;
  uint32_t arguments = e->calls->storage->paths[target].arguments;
  if (e->storage_path) {
    fprintf(out, "  %%result%u = getelementptr %%Value, ptr %%pass, i32 %u\n", pc,
            STORAGE_ARGUMENTS);
  } else {
    address(e, pc, "result", a[0]);
  }
  for (uint32_t n = 0; n < arguments && n < count; ++n) {
    if (e->storage_path) {
      /* A pointer into the registers would keep all of them in memory. */
      fprintf(out,
              "  %%from%u_%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
              "  %%arg%u_%u = getelementptr %%Value, ptr %%pass, i32 %u\n"
              "  call void @zx_value_copy(ptr %%arg%u_%u, ptr %%from%u_%u)\n",
              pc, n, a[n + 2], pc, n, n, pc, n, pc, n);
      continue;
    }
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
  /* Inside a loop the checks that hold for every turn can then leave it. */
  fputs(e->loop_path ? ") alwaysinline\n" : ")\n", out);
}

static void storage_call(Emitter *e, uint32_t pc, const ZxInstruction *op) {
  uint32_t target = storage_callee(e->calls, e->f, pc) - 1;
  if (!use_storage_path(e->calls, target)) {
    zx_error("native storage plan changed");
  }
  FILE *out = e->out;
  char text[64];
  if (op->op == ZX_OP_DIRECT) {
    /* The target is fixed and captures nothing, so its closure is not read. */
    fprintf(out, "  %%who%u = getelementptr i8, ptr null, i32 0\n", pc);
  } else {
    const char *runtime = runtime_operand(out, e->calls, target, pc * 3, text);
    address(e, pc, "held", op->args[1]);
    fprintf(out,
            "  %%who%u = getelementptr %%Value, ptr %%pass, i32 %u\n"
            "  call void @zx_value_copy(ptr %%who%u, ptr %%held%u)\n",
            pc, STORAGE_ARGUMENTS + 1, pc, pc);
    fprintf(out,
            "  %%match%u = call i32 @zx_closure_runs(ptr %%who%u, i32 %s)\n"
            "  %%live%u = icmp ne i32 %%match%u, 0\n"
            "  br i1 %%live%u, label %%try%u, label %%reject\ntry%u:\n",
            pc, pc, runtime, pc, pc, pc, pc, pc);
  }
  run_path(e, pc, target, "-1", op->count - 2, op->args);
  fprintf(out, "  br i1 %%hit%u, label %%ran%u, label %%reject\nran%u:\n", pc, pc, pc);
  address(e, pc, "kept", op->args[0]);
  fprintf(out, "  call void @zx_value_copy(ptr %%kept%u, ptr %%result%u)\n", pc, pc);
}

/* Call the predicted function TARGET through the helper all such calls share.
 * Carrying the guard, the path and the original call at every site multiplied
 * the size of programs that call small library functions for each operation. */
static int guarded_call(Emitter *e, const ZxInstruction *op, uint32_t target,
                        uint32_t any_closure) {
  const NativeCalls *calls = e->calls;
  if (!calls || !calls->storage || op->count > CALL_OPERANDS ||
      op->count - 2 < calls->program->functions[target].arity ||
      !use_storage_path(calls, target)) {
    return 0;
  }
  StorageCall call = {target, op->count, any_closure, {0}};
  uint32_t words[CALL_OPERANDS * 4], count = 0;
  for (uint32_t k = 0; k < op->count; k++) {
    uint32_t load = k && e->pending ? e->pending[op->args[k]] : 0;
    if (!load) {
      call.kinds[k] = 'r';
      words[count++] = frame_copy(e, op->args[k], 1);
      continue;
    }
    const ZxInstruction *def = e->f->code + load - 1;
    call.kinds[k] = def->op == ZX_OP_STRING ? 's' : def->op == ZX_OP_NUMBER ? 'n' : 'g';
    for (uint32_t j = call.kinds[k] != 'g'; j < def->count; j++) {
      if (call.kinds[k] == 'n' && narrow_indices(calls)) {
        words[count++] = def->args[j] & UINT16_MAX;
        words[count++] = def->args[j] >> 16;
      } else {
        words[count++] = def->args[j];
      }
    }
    e->pending[op->args[k]] = 0;
  }
  StorageTargets *targets = calls->storage;
  uint32_t i = 0;
  while (i < targets->call_count && (targets->calls[i].target != target ||
                                     targets->calls[i].any_closure != any_closure ||
                                     strcmp(targets->calls[i].kinds, call.kinds))) {
    i++;
  }
  if (i == targets->call_count) {
    if (i == targets->call_capacity) {
      targets->call_capacity = i ? i * 2 : 16;
      targets->calls =
          realloc(targets->calls, targets->call_capacity * sizeof *targets->calls);
      if (!targets->calls) {
        zx_error("out of memory");
      }
    }
    targets->calls[targets->call_count++] = call;
  }
  runtime_runs(e);
  fprintf(e->out, "  call void @try_zx_%u_%u_%s(ptr %%ctx, ptr %%regs, ", target,
          any_closure, call.kinds);
  index_operand(e, words, count);
  fputs(")\n", e->out);
  return 1;
}

/* Point NAME at operand K, whose words start at WORD. */
static uint32_t guarded_operand(FILE *out, const NativeCalls *calls, char kind,
                                const char *name, uint32_t k, uint32_t word) {
  if (kind != 'n') {
    fprintf(out, "  %%index%u = call i32 @zx_index(ptr %%words, i32 %u)\n", k, word);
  }
  switch (kind) {
  case 'r':
    fprintf(out, "  %%%s = getelementptr %%Value, ptr %%regs, i32 %%index%u\n", name,
            k);
    return 1;
  case 's':
    fprintf(out,
            "  %%pool%u = getelementptr %%Context, ptr %%ctx, i32 0, i32 1\n"
            "  %%strings%u = load ptr, ptr %%pool%u\n"
            "  %%%s = getelementptr %%Value, ptr %%strings%u, i32 %%index%u\n",
            k, k, k, name, k, k);
    return 1;
  case 'g':
    fprintf(out,
            "  %%keep%u = getelementptr %%Value, ptr %%regs, i32 %%index%u\n"
            "  %%module%u = call i32 @zx_index(ptr %%words, i32 %u)\n"
            "  %%slot%u = call i32 @zx_index(ptr %%words, i32 %u)\n"
            "  %%table%u = getelementptr %%Context, ptr %%ctx, i32 0, i32 2\n"
            "  %%modules%u = load ptr, ptr %%table%u\n"
            "  %%home%u = getelementptr %%Module, ptr %%modules%u, i32 %%module%u, "
            "i32 5\n"
            "  %%slots%u = load ptr, ptr %%home%u\n"
            "  %%%s = getelementptr %%Value, ptr %%slots%u, i32 %%slot%u\n",
            k, k, k, word + 1, k, word + 2, k, k, k, k, k, k, k, k, name, k, k);
    return 3;
  default:
    fprintf(out,
            "  %%%s = alloca %%Value, align 16\n"
            "  store i32 %u, ptr %%%s\n"
            "  %%word%u = getelementptr %s, ptr %%words, i32 %u\n"
            "  %%bits%u = load i64, ptr %%word%u, align 2\n"
            "  %%number%u = getelementptr %%Value, ptr %%%s, i32 0, i32 1\n"
            "  store i64 %%bits%u, ptr %%number%u\n",
            name, ZX_NUMBER, name, k, index_type(calls), word, k, k, k, name, k, k);
    return narrow_indices(calls) ? 4 : 2;
  }
}

static void emit_storage_call(FILE *out, const NativeCalls *calls, StorageCall call) {
  uint32_t arguments = calls->storage->paths[call.target].arguments;
  uint32_t given = call.words - 2, word = 0;
  char text[64];
  fprintf(out,
          "define %s void @try_zx_%u_%u_%s(ptr %%ctx, ptr %%regs, ptr %%words) "
          "noinline {\nentry:\n",
          shared_linkage(calls), call.target, call.any_closure, call.kinds);
  for (uint32_t k = 0; k < call.words; k++) {
    char name[16];
    if (k < 2) {
      snprintf(name, sizeof name, "%s", k ? "who" : "out");
    } else {
      snprintf(name, sizeof name, "arg%u", k - 2);
    }
    word += guarded_operand(out, calls, call.kinds[k], name, k, word);
  }
  const char *runtime = runtime_operand(out, calls, call.target, 0, text);
  fprintf(out,
          "  %%match = call i32 @%s(ptr %%who, i32 %s)\n"
          "  %%live = icmp ne i32 %%match, 0\n"
          "  br i1 %%live, label %%try, label %%original, !prof !8\ntry:\n"
          "  %%hit = call i1 @storage_zx_%u(ptr %%ctx, i32 %s, ptr %%who, ptr %%out",
          call.any_closure ? "zx_closure_runs" : "zx_closure_is", runtime, call.target,
          runtime);
  for (uint32_t n = 0; n < arguments; n++) {
    if (n < given) {
      fprintf(out, ", ptr %%arg%u", n);
    } else {
      fputs(", ptr @zx_undefined", out);
    }
  }
  /* On a miss the original call polls and rechecks its target. */
  fprintf(out,
          ")\n  br i1 %%hit, label %%done, label %%original, !prof !8\noriginal:\n"
          "  %%arguments = alloca %%Value, i32 %u, align 16\n",
          given ? given : 1);
  /* The caller's registers keep what the call uses alive, even when the called
   * function stores something else in a global it came from. */
  for (uint32_t k = 1; k < call.words; k++) {
    if (call.kinds[k] == 'g') {
      char name[16] = "who";
      if (k > 1) {
        snprintf(name, sizeof name, "arg%u", k - 2);
      }
      fprintf(out, "  call void @zx_value_copy(ptr %%keep%u, ptr %%%s)\n", k, name);
    }
  }
  const char *who = call.kinds[1] == 'g' ? "keep1" : "who";
  for (uint32_t n = 0; n < given; n++) {
    fprintf(out,
            "  %%pass%u = getelementptr %%Value, ptr %%arguments, i32 %u\n"
            "  call void @zx_value_copy(ptr %%pass%u, ptr %%arg%u)\n",
            n, n, n, n);
  }
  if (call.any_closure || given < calls->program->functions[call.target].arity) {
    fprintf(out,
            "  call void @zx_ir_call(ptr %%ctx, ptr %%out, ptr %%%s, ptr %%arguments, "
            "i32 %u)\n",
            who, given);
  } else {
    uint32_t id = calls->runtime_ids ? calls->runtime_ids[call.target] : call.target;
    runtime = runtime_operand(out, calls, id, 1, text);
    fprintf(out,
            "  call void @zx_shared_call_passed(ptr %%ctx, ptr %%out, ptr %%%s, "
            "ptr %%arguments, i32 %u, i32 %s, ptr @fn_zx_%u)\n",
            who, given, runtime, call.target);
  }
  fputs("  br label %done\ndone:\n  ret void\n}\n", out);
}
