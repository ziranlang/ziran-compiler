#ifndef ZIRAN_NATIVE_FAST_CALLS_H
#define ZIRAN_NATIVE_FAST_CALLS_H

/* A small function, written a second time without a frame.
 *
 * Fast loops and other such functions, called leaves here, call it directly. It has
 * the typed variables of a fast loop for its whole body. It either does all its work
 * or none: where something unusual comes up it puts back what it wrote and answers
 * LEAF_REFUSED for the tag, and the ordinary call does everything from the start.
 * Nobody can tell, because it only reads, calculates and replaces values that are
 * already there. It has no loop and never calls itself, so it is always short. */
enum { LEAF_LENGTH = 128, LEAF_SIZE = 256, LEAF_HEIGHT = 8, LEAF_REFUSED = 255 };

enum { LEAF_UNKNOWN, LEAF_REJECTED, LEAF_READY, LEAF_QUEUED };

typedef struct FastLeaf {
  unsigned char state, result; /* The type of what it answers, or 255. */
  unsigned char writes, height, bound, typed;
  unsigned char assigns; /* Variables that others see, see FAST_CAPTURED. */
  uint16_t size;
  uint32_t order;        /* When it was found. A leaf calls only earlier ones. */
  uint16_t keeps, gives; /* Parameters that it stores, and that it can answer. */
  uint32_t fresh; /* The position that makes all its answers, plus one. A call then */
  uint64_t maker; /* passes one to use again or null. See fast_source_of(). */
} FastLeaf;

/* The operand that holds argument N of a call, or 0. */
/* The operation on an array that a call of a method can only mean, because no function
 * of the program has the method's name, or 0. A leaf could not take it back. */
static uint32_t fast_list_method(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const NativeCalls *calls = l->e->calls;
  if (op->op != ZX_OP_METHOD || l->leaf || !calls->storage ||
      (op->count != 3 && op->count != 4)) {
    return 0;
  }
  const MethodTargets *methods = method_targets(calls, op->args[2]);
  uint32_t bit = op->count == 4 ? ZX_LIST_PUSH : ZX_LIST_POP;
  return !methods->many && !methods->id[0] &&
                 fast_names(l, op->args[2] + 1, bit == ZX_LIST_PUSH ? "push" : "pop")
             ? bit
             : 0;
}

static uint32_t fast_argument(const ZxInstruction *op, uint32_t n) {
  uint32_t k = op->op == ZX_OP_METHOD && !n ? 1 : n + 2;
  return k < op->count ? k : 0;
}

/* A leaf whose answer is only handed on can end in a call that writes. */
static int fast_tail(const FastLoop *l, uint32_t pc) {
  const ZxFunction *f = l->f;
  while (++pc < f->length && !l->flow->label[pc]) {
    switch (f->code[pc].op) {
    case ZX_OP_RETURN:
      return 1;
    case ZX_OP_LINE:
    case ZX_OP_MOVE:
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_NULL:
    case ZX_OP_UNDEFINED:
      continue;
    }
    break;
  }
  return 0;
}

static FastLeaf *leaf_state(const NativeCalls *calls, uint32_t id);
static FastText fast_spare(FastLoop *l, uint32_t pc);
static void leaf_facts(FastLoop *l, uint32_t count, FastLeaf *leaf);

/* What a call of the leaf assigns, for the caller. */
static int fast_leaf_assigns(const FastLoop *l, uint32_t id) {
  int assigns = leaf_state(l->e->calls, id)->assigns;
  return (assigns & FAST_CAPTURED) |
         (assigns & (FAST_SHARED | FAST_ANYWHERE) ? FAST_ANYWHERE : 0);
}

/* The parameter whose value REG holds everywhere, plus one. */
static uint32_t fast_parameter(const ZxFunction *f, uint32_t reg) {
  uint32_t found = 0, writes = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_CLEAR
            ? reg >= op->args[0] && reg - op->args[0] < op->args[1]
            : op->count && copy_operand(op, 0) & OPERAND_WRITES && op->args[0] == reg) {
      found = op->op == ZX_OP_ARGUMENT && op->args[1] < f->arity ? op->args[1] + 1 : 0;
      writes++;
    }
  }
  return writes == 1 ? found : 0;
}

/* The closure that REG can only have been given at PC, plus one: made there, read from
 * a variable that holds no other, or made by the function that was called. */
static uint32_t fast_made_target(const NativeCalls *calls, const ZxFunction *home,
                                 const ZxFunction *f, uint32_t pc, uint32_t reg,
                                 uint32_t depth) {
  for (uint32_t seen = 0; depth && pc-- && seen < LEAF_LENGTH; seen++) {
    const ZxInstruction *op = f->code + pc;
    const uint32_t *a = op->args;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_RETURN || op->op == ZX_OP_THROW) {
      return 0;
    }
    if (!op->count || !(copy_operand(op, 0) & OPERAND_WRITES) || a[0] != reg) {
      continue;
    }
    if (op->op == ZX_OP_MOVE) {
      reg = a[1];
      continue;
    }
    if (op->op == ZX_OP_LOCAL_GET) {
      return local_target(calls, home, a[1]);
    }
    if (op->op != ZX_OP_CALL && op->op != ZX_OP_DIRECT) {
      return op->op == ZX_OP_CLOSURE ? a[1] + 1 : 0;
    }
    uint32_t callee = op->op == ZX_OP_DIRECT ? a[1] + 1 : 0;
    if (!callee && !(callee = storage_target(calls, home, f, pc, a[1]))) {
      callee = fast_made_target(calls, home, f, pc, a[1], depth - 1);
    }
    if (!callee || callee > calls->program->function_count) {
      return 0;
    }
    const ZxFunction *made = calls->program->functions + callee - 1;
    for (uint32_t i = 0; i < made->length && i < LEAF_LENGTH; i++) {
      uint32_t target =
          made->code[i].op == ZX_OP_RETURN
              ? fast_made_target(calls, made, made, i, made->code[i].args[0], depth - 1)
              : 0;
      if (target) {
        return target;
      }
    }
    return 0;
  }
  return 0;
}

/* The leaves that the call at PC may run. The choice is only a guess: the call
 * checks the function it finds. */
static uint32_t fast_callees(FastLoop *l, uint32_t pc, uint32_t ids[FAST_TARGETS]) {
  const NativeCalls *calls = l->e->calls;
  const ZxInstruction *op = l->f->code + pc;
  uint32_t found[FAST_TARGETS] = {0}, count = 0;
  if (!calls->storage) {
    return 0;
  }
  if (op->op == ZX_OP_METHOD) {
    const MethodTargets *methods = method_targets(calls, op->args[2]);
    if (methods->many) {
      return 0;
    }
    memcpy(found, methods->id, sizeof found);
  } else if (op->op == ZX_OP_DIRECT) {
    found[0] = storage_callee(calls, l->f, pc);
  } else {
    const ZxFunction *home = calls->program->functions + l->e->id;
    found[0] = storage_target(calls, home, l->f, pc, op->args[1]);
    if (!found[0]) {
      found[0] = fast_made_target(calls, home, l->f, pc, op->args[1], 4);
    }
    uint32_t parameter = found[0] ? 0 : fast_parameter(l->f, op->args[1]);
    if (parameter) {
      const MethodTargets *passed = passed_targets(calls, l->e->id, parameter - 1);
      if (!passed->many) {
        memcpy(found, passed->id, sizeof found);
      }
    }
  }
  for (uint32_t i = 0; i < FAST_TARGETS && found[i]; i++) {
    const FastLeaf *leaf = leaf_state(calls, found[i] - 1);
    if (leaf->state >= LEAF_READY && leaf->order < l->order &&
        (!l->leaf || !leaf->writes || fast_tail(l, pc))) {
      ids[count++] = found[i] - 1;
    }
  }
  return count;
}

static int fast_call_writes(FastLoop *l, uint32_t pc) {
  uint32_t ids[FAST_TARGETS], count = fast_callees(l, pc, ids);
  int writes = fast_list_method(l, pc) == ZX_LIST_POP;
  while (count--) {
    writes |= leaf_state(l->e->calls, ids[count])->writes;
  }
  return writes;
}

/* What the call can answer. After a call that wrote, nothing may go back to its
 * start, so its answer is only checked where it is used. */
static void fast_learn_call(FastLoop *l, uint32_t pc, FastWeb *d) {
  uint32_t list = fast_list_method(l, pc);
  if (list) {
    fast_limit(l, d, list == ZX_LIST_PUSH, 0, 0);
    if (list == ZX_LIST_POP && !d->late) {
      l->changed = d->late = 1;
    }
    return;
  }
  uint32_t ids[FAST_TARGETS], count = fast_callees(l, pc, ids);
  unsigned type = leaf_state(l->e->calls, ids[0])->result;
  int writes = 0;
  for (uint32_t i = 0; i < count; i++) {
    const FastLeaf *leaf = leaf_state(l->e->calls, ids[i]);
    type = leaf->result == type ? type : 255;
    writes |= leaf->writes;
  }
  int open = type == 255 && !writes;
  fast_limit(l, d, open || type == ZX_NUMBER, type == ZX_BOOLEAN, open);
  if (type == 255 && writes && !d->late) {
    l->changed = d->late = 1;
  }
}

/* The most calls that can be active at once inside the loop or leaf. */
static uint32_t fast_height(FastLoop *l) {
  uint32_t height = 0, ids[FAST_TARGETS];
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    uint32_t count =
        fast_inside(l, pc) && fast_calls(l->f->code + pc) && !(l->makes && l->makes[pc])
            ? fast_callees(l, pc, ids)
            : 0;
    while (count--) {
      const FastLeaf *leaf = leaf_state(l->e->calls, ids[count]);
      height = leaf->height > height ? leaf->height : height;
      l->size += leaf->size;
      l->writes |= leaf->writes;
    }
  }
  return height;
}

/* Whether the runner would let the loop's calls have their frames now. */
static FastText fast_admission(FastLoop *l) {
  char text[64];
  uint32_t height = fast_height(l), site = l->names++;
  FILE *out = l->out;
  const char *id = runtime_operand(out, l->e->calls, l->e->id, site, text);
  FastText go = fast_emit(l, "call i32 @zx_ir_scalar_leaf(ptr %%ctx, i32 %s, i32 %u)",
                          id, height);
  return fast_emit(l, "icmp ne i32 %s, 0", go.s);
}

static void leaf_queue(const NativeCalls *calls, uint32_t id) {
  StorageTargets *targets = calls->storage;
  if (targets->leaves[id].state == LEAF_READY) {
    targets->leaves[id].state = LEAF_QUEUED;
    targets->leaf_ids[targets->leaf_count++] = id;
  }
}

/* Call the leaf of the function that is really there, if it has one. */
/* The array of web W has SIZE items at ITEMS now: tell every view of it. */
static void fast_resized(FastLoop *l, FastText heap, FastText items, FastText size) {
  for (uint32_t i = 0; i < l->registers + 1 + l->end - l->head; i++) {
    const FastWeb *w = l->webs + i;
    if (!w->used || w->cls != FAST_VALUE || !(w->wants & WANTS_VIEW)) {
      continue;
    }
    FastText x = fast_emit(l, "load i64, ptr %%x.w%u", i);
    FastText same = fast_emit(l, "icmp eq i64 %s, %s", x.s, heap.s);
    FastText n = fast_emit(l, "load i64, ptr %%length%u", i);
    n = fast_emit(l, "select i1 %s, i64 %s, i64 %s", same.s, size.s, n.s);
    FastText p = fast_emit(l, "load ptr, ptr %%place%u", i);
    p = fast_emit(l, "select i1 %s, ptr %s, ptr %s", same.s, items.s, p.s);
    fprintf(l->out, "  store i64 %s, ptr %%length%u\n  store ptr %s, ptr %%place%u\n",
            n.s, i, p.s, i);
  }
}

/* Put V behind the last item of the array BASE. */
static FastText fast_append(FastLoop *l, FastPair base, FastPair v, FastText name,
                            uint32_t bit) {
  FastText items = fast_emit(
      l, "call ptr @zx_fast_room(ptr %%ctx, i32 %s, i64 %s, ptr %s, i32 %u)%s",
      base.tag.s, base.payload.s, name.s, bit, fast_apart(l));
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", items.s));
  FastText heap = fast_emit(l, "inttoptr i64 %s to ptr", base.payload.s);
  FastText at = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 4", heap.s);
  FastText size = fast_emit(l, "load ptr, ptr %s, !tbaa !10", at.s);
  size = fast_emit(l, "ptrtoint ptr %s to i64", size.s);
  FastText slot =
      fast_emit(l, "getelementptr %%Value, ptr %s, i64 %s", items.s, size.s);
  FastText payload =
      fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
  size = fast_emit(l, "add nuw nsw i64 %s, 1", size.s);
  FastText count = fast_emit(l, "inttoptr i64 %s to ptr", size.s);
  fprintf(l->out,
          "  store i32 %s, ptr %s, !tbaa !14\n  store i64 %s, ptr %s, !tbaa !14\n"
          "  store ptr %s, ptr %s, !tbaa !10\n",
          v.tag.s, slot.s, v.payload.s, payload.s, count.s, at.s);
  fast_resized(l, base.payload, items, size);
  return size;
}

/* push and pop */
static void fast_list(FastLoop *l, uint32_t pc, uint32_t bit) {
  const ZxInstruction *op = l->f->code + pc;
  const FastWeb *d = fast_at(l, pc, 0);
  FastPair base = fast_pair(l, pc, 1), v;
  FastText name = fast_emit(l, "load ptr, ptr %%key%u", op->args[2]);
  if (bit == ZX_LIST_PUSH) {
    v = fast_pair(l, pc, 3);
    fast_set_int(l, d, fast_append(l, base, v, name, bit), 0, INT32_MAX);
    return;
  }
  FastText items = fast_emit(
      l, "call ptr @zx_fast_room(ptr %%ctx, i32 %s, i64 %s, ptr %s, i32 %u)%s",
      base.tag.s, base.payload.s, name.s, bit, fast_apart(l));
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", items.s));
  FastText heap = fast_emit(l, "inttoptr i64 %s to ptr", base.payload.s);
  FastText at = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 4", heap.s);
  FastText size = fast_emit(l, "load ptr, ptr %s, !tbaa !10", at.s);
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", size.s));
  size = fast_emit(l, "ptrtoint ptr %s to i64", size.s);
  size = fast_emit(l, "sub nuw nsw i64 %s, 1", size.s);
  FastText slot =
      fast_emit(l, "getelementptr %%Value, ptr %s, i64 %s", items.s, size.s);
  FastText payload =
      fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
  v.tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
  fast_check(l, fast_emit(l, "icmp ne i32 %s, %u", v.tag.s, ZX_VOID));
  v.payload = fast_emit(l, "load i64, ptr %s, !tbaa !14", payload.s);
  FastText count = fast_emit(l, "inttoptr i64 %s to ptr", size.s);
  fprintf(l->out, "  store ptr %s, ptr %s, !tbaa !10\n", count.s, at.s);
  fast_resized(l, base.payload, items, size);
  fast_set_pair(l, d, v);
}

static void fast_call(FastLoop *l, uint32_t pc) {
  uint32_t list = fast_list_method(l, pc);
  if (list) {
    fast_list(l, pc, list);
    return;
  }
  FILE *out = l->out;
  const NativeCalls *calls = l->e->calls;
  const ZxInstruction *op = l->f->code + pc;
  uint32_t ids[FAST_TARGETS], count = fast_callees(l, pc, ids), n = l->names++;
  FastText body = fast_text_of("null"), runs = {{0}}, spare = fast_spare(l, pc);
  if (op->op == ZX_OP_METHOD) {
    uint32_t field =
        fast_field(l, fast_at(l, pc, 1), (op->args[2] + 1) | FAST_METHOD, 0);
    body =
        l->leaf ? fast_place(l, field) : fast_emit(l, "load ptr, ptr %%field%u", field);
    fast_check(l, fast_emit(l, "icmp ne ptr %s, null", body.s));
  } else if (op->op == ZX_OP_CALL) {
    FastPair v = fast_pair(l, pc, 1);
    fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_FUNCTION));
    body = fast_emit(l, "inttoptr i64 %s to ptr", v.payload.s);
    FastText kind = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 2", body.s);
    kind = fast_emit(l, "load i16, ptr %s, !tbaa !10", kind.s);
    fast_check(l, fast_emit(l, "icmp eq i16 %s, %d", kind.s, ZX_HEAP_CLOSURE));
  }
  if (op->op != ZX_OP_DIRECT) {
    runs = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 3", body.s);
    runs = fast_emit(l, "load i32, ptr %s, !tbaa !10", runs.s);
  }
  uint32_t most = 0;
  for (uint32_t i = 0; i < count; i++) {
    uint32_t arity = calls->program->functions[ids[i]].arity;
    most = arity > most ? arity : most;
  }
  FastPair given[FAST_TARGETS * 4];
  for (uint32_t k = 0; k < most; k++) {
    uint32_t at = fast_argument(op, k);
    given[k] = at ? fast_pair(l, pc, at)
                  : (FastPair){fast_text_of("%u", ZX_VOID), fast_text_of("0")};
  }
  for (uint32_t i = 0; i < count; i++) {
    leaf_queue(calls, ids[i]);
    if (op->op == ZX_OP_DIRECT) {
      fprintf(out, "  br label %%run%u.0\n", n);
    } else {
      char text[64];
      const char *id = runtime_operand(out, calls, ids[i], l->names++, text);
      FastText same = fast_emit(l, "icmp eq i32 %s, %s", runs.s, id);
      if (i + 1 < count) {
        fprintf(out, "  br i1 %s, label %%run%u.%u, label %%other%u.%u\n", same.s, n, i,
                n, i);
      } else {
        fprintf(out, "  br i1 %s, label %%run%u.%u, label %s, !prof !8\n", same.s, n, i,
                fast_leave(l).s);
      }
    }
    fprintf(out,
            "run%u.%u:\n  %%r%u.%u = call {i32, i64} @leaf_zx_%u(ptr %%ctx, ptr %s", n,
            i, n, i, ids[i], body.s);
    for (uint32_t k = 0; k < calls->program->functions[ids[i]].arity; k++) {
      fprintf(out, ", i32 %s, i64 %s", given[k].tag.s, given[k].payload.s);
    }
    if (leaf_state(calls, ids[i])->fresh) {
      fprintf(out, ", ptr %s", spare.s[0] ? spare.s : "null");
    }
    fprintf(out, ")\n  br label %%ran%u\n", n);
    if (i + 1 < count) {
      fprintf(out, "other%u.%u:\n", n, i);
    }
  }
  fprintf(out, "ran%u:\n  %%r%u = phi {i32, i64} ", n, n);
  for (uint32_t i = 0; i < count; i++) {
    fprintf(out, "%s[%%r%u.%u, %%run%u.%u]", i ? ", " : "", n, i, n, i);
  }
  fputc('\n', out);
  FastPair v;
  v.tag = fast_emit(l, "extractvalue {i32, i64} %%r%u, 0", n);
  v.payload = fast_emit(l, "extractvalue {i32, i64} %%r%u, 1", n);
  fast_check(l, fast_emit(l, "icmp ne i32 %s, %d", v.tag.s, LEAF_REFUSED));
  fast_set_pair(l, fast_at(l, pc, 0), v);
}

/* The operation in the block from START that gives REG its value at PC. */
static const ZxInstruction *fast_giver(const ZxFunction *f, uint32_t start, uint32_t pc,
                                       uint32_t reg) {
  while (pc-- > start) {
    const ZxInstruction *op = f->code + pc;
    if (copy_operand(op, 0) & OPERAND_WRITES && op->count && op->args[0] == reg) {
      return op;
    }
  }
  return NULL;
}

/* Whether the operation reads REG, or may. */
static int fast_reads(const ZxInstruction *op, uint32_t reg) {
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS && op->args[k] == reg) {
      return 1;
    }
  }
  return 0;
}

/* Whether nothing after PC in its block that ends at END, or later, reads REG. */
static int fast_unread(const FastLoop *l, uint32_t pc, uint32_t end, uint32_t reg) {
  uint64_t live[4] = {0};
  copy_exit(l->flow, end, live);
  for (uint32_t i = end; --i > pc;) {
    copy_step(l->f, l->f->code + i, live);
  }
  return !copy_live(live, reg);
}

/* Find what makes instances of classes from PC to END. The runner would make an
 * empty record, give it its class, and add one field after the other. Nobody can see
 * that record before it is used otherwise, so a leaf makes it once, with all fields. */
static void fast_makes(FastLoop *l, uint32_t pc, uint32_t end) {
  const ZxFunction *f = l->f;
  for (uint32_t at = pc; at < end; at++) {
    const ZxInstruction *op = f->code + at;
    const uint32_t *a = op->args;
    if (op->op != ZX_OP_CALL || op->count < 4) {
      continue;
    }
    const ZxInstruction *what = fast_giver(f, pc, at, a[1]);
    const ZxInstruction *kind = fast_giver(f, pc, at, a[2]);
    const ZxInstruction *empty = fast_giver(f, pc, at, a[3]);
    if (!what || !kind || !empty || what->op != ZX_OP_BUILTIN ||
        what->args[1] != ZX_BUILTIN_INSTANCE || kind->op != ZX_OP_NUMBER ||
        empty->op != ZX_OP_OBJECT || empty->count != 1 || a[1] == a[3] ||
        !fast_unread(l, at, end, a[1]) || !fast_unread(l, at, end, a[3])) {
      continue;
    }
    int alone = 1;
    for (uint32_t i = (uint32_t)(what - f->code) + 1; i < at; i++) {
      alone &= !fast_reads(f->code + i, a[1]);
    }
    for (uint32_t i = (uint32_t)(empty - f->code) + 1; i < at; i++) {
      alone &= !fast_reads(f->code + i, a[3]);
    }
    if (!alone) {
      continue;
    }
    uint32_t names[FAST_SOURCES], count = 0, last = at;
    for (uint32_t i = at + 1; i < end && count < FAST_SOURCES; i++) {
      const ZxInstruction *set = f->code + i;
      if (set->op == ZX_OP_SET && set->args[0] == a[0] && set->args[1] != a[0] &&
          set->args[2] != a[0]) {
        const ZxInstruction *key = fast_giver(f, pc, i, set->args[1]);
        uint32_t n = 0;
        if (!key || key->op != ZX_OP_STRING) {
          break;
        }
        while (n < count && names[n] != key->args[1]) {
          n++;
        }
        if (n < count || fast_names(l, key->args[1] + 1, "__proto__")) {
          break;
        }
        names[count++] = key->args[1];
        last = i;
        l->makes[i] = MAKES_FIELD;
      } else if (fast_reads(set, a[0]) || fast_calls(set) ||
                 (set->count && copy_operand(set, 0) & OPERAND_WRITES &&
                  set->args[0] == a[0])) {
        break;
      }
    }
    l->makes[what - f->code] = l->makes[empty - f->code] = l->makes[at] = MAKES_LATER;
    l->makes[last] = MAKES_RECORD;
    for (uint32_t i = at; i <= last; i++) {
      l->made[i] = at;
    }
  }
}

/* Keep the value of a field, and make the record with the last. */
static void fast_instance(FastLoop *l, uint32_t pc) {
  const ZxFunction *f = l->f;
  uint32_t at = l->made[pc], start = l->start[l->flow->block[at]];
  uint32_t names[FAST_SOURCES], count = 0;
  for (uint32_t i = at + 1; i <= pc; i++) {
    if (l->makes[i] >= MAKES_FIELD) {
      names[count++] = fast_giver(f, start, i, f->code[i].args[1])->args[1];
    }
  }
  if (count) {
    fast_item(l, at, count - 1, fast_pair(l, pc, 2));
  }
  if (l->makes[pc] == MAKES_RECORD) {
    const ZxInstruction *kind = fast_giver(f, start, at, f->code[at].args[2]);
    uint64_t bits = ((uint64_t)kind->args[2] << 32) | kind->args[1];
    double number;
    memcpy(&number, &bits, sizeof number);
    fast_room(l, at, count);
    fast_record(l, fast_at(l, at, 0), at, (uint32_t)number, names, count);
  }
}

/* Find the blocks that lead to a return through operations with a fast form. */
static int leaf_body(FastLoop *l) {
  const ZxFunction *f = l->f;
  const CopyFlow *flow = l->flow;
  unsigned char *good = calloc(flow->count, 1);
  uint32_t next[2];
  int returns = 0;
  if (!good) {
    zx_error("out of memory");
  }
  for (uint32_t b = flow->count; b--;) {
    uint32_t pc = l->start[b], end = pc < f->length ? fast_block_end(l, pc) : pc;
    if (pc >= f->length || !fast_able(l, pc, end)) {
      continue;
    }
    good[b] = f->code[end - 1].op == ZX_OP_RETURN;
    for (uint32_t count = fast_targets(f, end, next); count--;) {
      good[b] |= next[count] >= end && good[flow->block[next[count]]];
    }
  }
  l->in[0] = good[0];
  for (uint32_t pc = 0; pc < f->length; pc = fast_block_end(l, pc)) {
    uint32_t end = fast_block_end(l, pc);
    if (!l->in[flow->block[pc]]) {
      continue;
    }
    l->end = end;
    for (uint32_t i = pc; i < end; i++) {
      const ZxInstruction *op = f->code + i;
      l->size += op->op != ZX_OP_LINE;
      int assigns = op->op == ZX_OP_CAPTURE_SET || op->op == ZX_OP_GLOBAL_SET;
      l->writes += assigns || (op->op == ZX_OP_SET && !l->makes[i]);
      l->assigns |= fast_assigned(l, i);
      l->locals |= fast_binds(op);
      l->calls |= fast_calls(op) && !l->makes[i];
      returns |= op->op == ZX_OP_RETURN;
    }
    for (uint32_t count = fast_targets(f, end, next); count--;) {
      if (next[count] >= end) {
        l->in[flow->block[next[count]]] = good[flow->block[next[count]]];
      }
    }
  }
  free(good);
  return returns && l->writes <= 32;
}

/* The type of everything the leaf answers, or 255. */
static unsigned leaf_result(const FastLoop *l) {
  unsigned type = 0;
  for (uint32_t pc = 0; pc < l->end; pc++) {
    if (fast_inside(l, pc) && l->f->code[pc].op == ZX_OP_RETURN) {
      const FastWeb *w = fast_at(l, pc, 0);
      unsigned one = fast_number_class(w)  ? ZX_NUMBER
                     : w->cls == FAST_BOOL ? ZX_BOOLEAN
                                           : 255;
      type = !type || type == one ? one : 255;
    }
  }
  return type;
}

typedef struct {
  Emitter e;
  CopyFlow flow;
  ForwardedCode code;
  FastLoop *l;
  uint32_t count;
} LeafPlan;

static int leaf_plan(const NativeCalls *calls, uint32_t id, uint32_t order,
                     LeafPlan *plan) {
  const ZxFunction *f = calls->program->functions + id;
  *plan = (LeafPlan){.e = {.calls = calls, .f = f, .id = id, .leaf_path = 1}};
  if (!f->length || f->length > LEAF_LENGTH || !f->registers || f->registers > 256 ||
      f->arity > FAST_TARGETS * 4 || f->debug_scope || f->types || f->signature ||
      f->result == ZX_RESULT_PACK || f->result == ZX_RESULT_ASYNC ||
      !copy_flow(f, &plan->flow)) {
    return 0;
  }
  FastLoop *l = plan->l = fast_open(&plan->e, &plan->code, &plan->flow, 0);
  l->leaf = 1;
  l->order = order;
  l->makes = calloc(f->length, 1);
  l->made = calloc(f->length, sizeof *l->made);
  if (!l->makes || !l->made) {
    zx_error("out of memory");
  }
  if (leaf_body(l)) {
    l->height = fast_height(l) + 1;
    if (l->size <= LEAF_SIZE && l->height <= LEAF_HEIGHT) {
      plan->count = fast_find(l);
    }
  }
  return plan->count != 0;
}

static void leaf_dispose(LeafPlan *plan) {
  if (plan->l) {
    fast_dispose(plan->l);
    copy_flow_dispose(&plan->flow);
  }
  operands_dispose(&plan->e.operands);
  operands_dispose(&plan->e.indices);
}

/* A function that only knows numbers has a body without values already. It serves as
 * a leaf if nothing in it can stop, read a slot or memory, or come back to it. */
static int leaf_typed(const NativeCalls *calls, uint32_t id, FastLeaf *leaf) {
  const ZxProgram *p = calls->program;
  const ZxFunction *f = p->functions + id;
  uint32_t height = 0;
  if (!calls->typed[id] || f->arity > FAST_TARGETS * 4) {
    return 0;
  }
  for (uint32_t k = 0; k < f->arity; k++) {
    if (f->types[k] != ZX01_F64) {
      return 0;
    }
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    const uint32_t *a = op->args;
    switch (op->op) {
    case ZX_OP_LINE:
    case ZX_OP_CLEAR:
    case ZX_OP_UNDEFINED:
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_TYPED_CONST:
    case ZX_OP_ARGUMENT:
    case ZX_OP_I32_ARGUMENT:
    case ZX_OP_TYPED_ARGUMENT:
    case ZX_OP_MOVE:
    case ZX_OP_TYPED_COMPARE:
    case ZX_OP_TYPED_SELECT:
    case ZX_OP_ARITH:
    case ZX_OP_UNARY:
    case ZX_OP_JUMP:
    case ZX_OP_BRANCH:
    case ZX_OP_RETURN:
      break;
    case ZX_OP_TYPED:
      if (a[2] == ZX01_SDIV || a[2] == ZX01_UDIV || a[2] == ZX01_SREM ||
          a[2] == ZX01_UREM) {
        return 0;
      }
      break;
    case ZX_OP_TYPED_CONVERT:
      if (a[1] == 5 || a[1] == 6) {
        return 0;
      }
      break;
    case ZX_OP_DIRECT: {
      const FastLeaf *callee = leaf_state(calls, a[1]);
      if (callee->state < LEAF_READY || !callee->typed) {
        return 0;
      }
      height = callee->height > height ? callee->height : height;
      break;
    }
    default:
      return 0;
    }
  }
  uint32_t result = f->types[f->arity];
  if (height >= LEAF_HEIGHT ||
      (result != ZX01_F64 && result != ZX01_I32 && result != ZX01_BOOL)) {
    return 0;
  }
  leaf->typed = 1;
  leaf->result = result == ZX01_BOOL ? ZX_BOOLEAN : ZX_NUMBER;
  leaf->height = (unsigned char)(height + 1);
  leaf->size = 8;
  return 1;
}

/* The leaf that enters such a body, if it gets numbers. */
static void leaf_typed_entry(FILE *out, const NativeCalls *calls, uint32_t id) {
  const FastLeaf *leaf = calls->storage->leaves + id;
  const ZxFunction *f = calls->program->functions + id;
  uint32_t result = f->types[f->arity];
  fprintf(out, "define %s {i32, i64} @leaf_zx_%u(ptr %%ctx, ptr %%closure",
          shared_linkage(calls), id);
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, ", i32 %%tag.%u, i64 %%bits.%u", k, k);
  }
  fputs(") {\n  %fit = and i1 true, true\n", out);
  for (uint32_t k = 0; k < f->arity; k++) {
    char before[16] = "";
    if (k) {
      snprintf(before, sizeof before, ".%u", k - 1);
    }
    fprintf(
        out,
        "  %%is%u = icmp eq i32 %%tag.%u, %u\n  %%fit.%u = and i1 %%fit%s, %%is%u\n", k,
        k, ZX_NUMBER, k, before, k);
  }
  fputs("  br i1 %fit", out);
  if (f->arity) {
    fprintf(out, ".%u", f->arity - 1);
  }
  fprintf(out,
          ", label %%numbers, label %%refuse, !prof !8\nrefuse:\n"
          "  ret {i32, i64} {i32 %d, i64 0}\nnumbers:\n",
          LEAF_REFUSED);
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, "  %%n%u = bitcast i64 %%bits.%u to double\n", k, k);
    typed_unboxed(out, ZX01_F64, k);
  }
  /* The caller has room for every call below, and the body uses no memory. */
  fprintf(out, "  %%v = call %s @zx_t%u(i32 %u, ptr null, ptr null", typed_ir(result),
          id, leaf->height);
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, ", double %%a%u", k);
  }
  fprintf(out, ")\n  %%number = %s %s %%v to double\n",
          result == ZX01_F64 ? "bitcast" : "uitofp", typed_ir(result));
  fprintf(out,
          "  %%payload = bitcast double %%number to i64\n"
          "  %%answer = insertvalue {i32, i64} {i32 %u, i64 0}, i64 %%payload, 1\n"
          "  ret {i32, i64} %%answer\n}\n",
          leaf->result);
}

/* Rejected while its own plan is open, so a leaf never contains itself. */
static FastLeaf *leaf_state(const NativeCalls *calls, uint32_t id) {
  StorageTargets *targets = calls->storage;
  if (!targets->leaves) {
    uint32_t count = calls->program->function_count;
    targets->leaves = calloc(count, sizeof *targets->leaves);
    targets->leaf_ids = calloc(count, sizeof *targets->leaf_ids);
    if (!targets->leaves || !targets->leaf_ids) {
      zx_error("out of memory");
    }
  }
  FastLeaf *leaf = targets->leaves + id;
  if (leaf->state == LEAF_UNKNOWN) {
    LeafPlan plan;
    leaf->state = LEAF_REJECTED;
    leaf->order = UINT32_MAX;
    if (calls->program->functions[id].types) {
      if (leaf_typed(calls, id, leaf)) {
        leaf->state = LEAF_READY;
        leaf->order = targets->leaf_finished++;
      }
      return leaf;
    }
    if (leaf_plan(calls, id, UINT32_MAX, &plan)) {
      leaf->state = LEAF_READY;
      leaf->result = (unsigned char)leaf_result(plan.l);
      leaf->writes = plan.l->writes != 0;
      leaf->assigns = (unsigned char)plan.l->assigns;
      leaf->height = (unsigned char)plan.l->height;
      leaf->size = (uint16_t)plan.l->size;
      leaf_facts(plan.l, plan.count, leaf);
      leaf->order = targets->leaf_finished++;
    }
    leaf_dispose(&plan);
  }
  return leaf;
}

static void emit_leaf(FILE *out, const NativeCalls *calls, uint32_t id) {
  FastLeaf *leaf = calls->storage->leaves + id;
  LeafPlan plan;
  if (leaf->typed) {
    leaf_typed_entry(out, calls, id);
    return;
  }
  if (!leaf_plan(calls, id, leaf->order, &plan)) {
    zx_error("native leaf plan changed");
  }
  FastLoop *l = plan.l;
  FastPart parts[4];
  l->fresh = leaf->fresh;
  plan.e.out = out;
  fast_parts(l, parts);
  fprintf(out, "define %s {i32, i64} @leaf_zx_%u(ptr %%ctx, ptr %%closure",
          shared_linkage(calls), id);
  for (uint32_t k = 0; k < l->f->arity; k++) {
    fprintf(out, ", i32 %%tag.%u, i64 %%bits.%u", k, k);
  }
  fputs(l->fresh ? ", ptr %reuse" : "", out);
  fprintf(out,
          ") {\nentry:\n  %%callee = alloca %%Value\n  store i32 %u, ptr %%callee\n"
          "  %%callee.p = getelementptr %%Value, ptr %%callee, i32 0, i32 1\n"
          "  store ptr %%closure, ptr %%callee.p\n",
          ZX_FUNCTION);
  fast_variables(l, out, plan.count);
  if (l->locals) {
    fprintf(out, "  %%locals = alloca [%u x %%Value], align 16\n", l->f->locals);
  }
  for (uint32_t n = 0; l->locals && n < l->f->locals; n++) {
    char tag[16], bits[16];
    snprintf(tag, sizeof tag, n < l->f->arity ? "%%tag.%u" : "%u",
             n < l->f->arity ? n : (unsigned)ZX_VOID);
    snprintf(bits, sizeof bits, n < l->f->arity ? "%%bits.%u" : "0", n);
    fprintf(out,
            "  %%local%u = getelementptr %%Value, ptr %%locals, i32 %u\n"
            "  call void @zx_local_new(ptr %%local%u, i32 %s, i64 %s)\n",
            n, n, n, tag, bits);
  }
  for (uint32_t n = 0; n < l->undos; n++) {
    fprintf(out,
            "  %%undo.bits%u = alloca i32\n  store i32 0, ptr %%undo.bits%u\n"
            "  %%undo.at%u = alloca ptr\n  %%undo.tag%u = alloca i32\n"
            "  %%undo.old%u = alloca i64\n",
            n, n, n, n, n);
  }
  fputs("  br label %start\nrefuse:\n", out);
  fast_undo(l, out);
  fprintf(out, "  ret {i32, i64} {i32 %d, i64 0}\nstart:\n%s%s  br label %%b0\n%s}\n",
          LEAF_REFUSED, parts[0].text, parts[1].text, parts[2].text);
  for (uint32_t n = 0; n < l->field_count; n++) {
    if (!(l->names_of[n] & FAST_METHOD)) {
      fprintf(out, "@leaf_field_%u_0_%u = %s global i32 0, align 4\n", id, n,
              shared_linkage(calls));
    }
  }
  for (int i = 0; i < 4; i++) {
    free(parts[i].text);
  }
  int bound = calls->unit_bindings && leaf->bound;
  leaf->bound = 1;
  emit_table(&plan.e, &plan.e.operands, "args", "i32", bound);
  emit_table(&plan.e, &plan.e.indices, "indices", index_type(calls), bound);
  leaf_dispose(&plan);
}

/* Write the leaves that this unit calls. A leaf can queue those it calls. */
static uint32_t emit_leaves(FILE *out, const NativeCalls *calls) {
  StorageTargets *targets = calls->storage;
  uint32_t count = 0;
  for (; count < targets->leaf_count; count++) {
    emit_leaf(out, calls, targets->leaf_ids[count]);
  }
  while (targets->leaf_count) {
    targets->leaves[targets->leaf_ids[--targets->leaf_count]].state = LEAF_READY;
  }
  return count;
}
#endif
