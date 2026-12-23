#ifndef ZIRAN_NATIVE_FAST_VALUES_H
#define ZIRAN_NATIVE_FAST_VALUES_H

/* What fast loops and leaves make: records, arrays, closures and the cells of captured
 * variables. And the variables that they read and assign in place. */

/* Room for the values of a new value, by the position that makes it. */
static void fast_room(FastLoop *l, uint32_t pc, uint32_t size) {
  for (uint32_t n = 0; n < l->made_count; n++) {
    if (l->made_at[n] == pc) {
      return; /* The blocks for another kind of array have it already. */
    }
  }
  l->made_at[l->made_count] = pc;
  l->made_size[l->made_count++] = size ? size : 1;
}

static void fast_item(FastLoop *l, uint32_t room, uint32_t n, FastPair v) {
  FastText at = fast_emit(l, "getelementptr %%Value, ptr %%made%u, i32 %u", room, n);
  FastText bits = fast_emit(l, "getelementptr %%Value, ptr %s, i32 0, i32 1", at.s);
  fprintf(l->out, "  store i32 %s, ptr %s\n  store i64 %s, ptr %s\n", v.tag.s, at.s,
          v.payload.s, bits.s);
}

/* The runner makes the value, unless it wants to collect first. */
static void fast_made(FastLoop *l, const FastWeb *d, unsigned type, FastText made) {
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", made.s));
  FastPair v = {fast_text_of("%u", type), {{0}}};
  v.payload = fast_emit(l, "ptrtoint ptr %s to i64", made.s);
  fast_set_pair(l, d, v);
}

/* Give a new value the values that wait in ROOM. */
static void fast_fill(FastLoop *l, FastText made, uint32_t room, uint32_t count) {
  if (!count) {
    return;
  }
  FastText items = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 7", made.s);
  items = fast_emit(l, "load ptr, ptr %s", items.s);
  for (uint32_t i = 0; i < count; i++) {
    FastText from =
        fast_emit(l, "getelementptr %%Value, ptr %%made%u, i32 %u", room, i);
    FastText to = fast_emit(l, "getelementptr %%Value, ptr %s, i32 %u", items.s, i);
    FastText tag = fast_emit(l, "load i32, ptr %s", from.s);
    fprintf(l->out, "  store i32 %s, ptr %s, !tbaa !14\n", tag.s, to.s);
    from = fast_emit(l, "getelementptr %%Value, ptr %s, i32 0, i32 1", from.s);
    to = fast_emit(l, "getelementptr %%Value, ptr %s, i32 0, i32 1", to.s);
    FastText bits = fast_emit(l, "load i64, ptr %s", from.s);
    fprintf(l->out, "  store i64 %s, ptr %s, !tbaa !14\n", bits.s, to.s);
  }
}

/* Make a record of a class, or a plain one for kind 0. NAMES are text numbers. */
static void fast_record(FastLoop *l, const FastWeb *d, uint32_t room, uint32_t kind,
                        uint32_t *names, uint32_t count) {
  ZxInstruction op = {.args = names, .count = count};
  FastText table = fast_text_of("null");
  if (count) {
    table = fast_emit(l, "getelementptr i32, ptr @%sargs%u, i32 %u",
                      l->leaf ? "leaf_" : "", l->e->id, operands(l->e, &op));
  }
  FastText made =
      fast_emit(l, "call ptr @zx_fast_record(ptr %%ctx, i32 %u, ptr %s, i32 0, i32 %u)",
                ZX_SHAPE(kind, count), table.s, (l->e->id + room) % ZX_SHAPES);
  fast_made(l, d, ZX_OBJECT, made);
  fast_fill(l, made, room, count);
}

static void fast_literal_value(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t names[FAST_ITEMS], count = 0, step = op->op == ZX_OP_OBJECT ? 2 : 1;
  for (uint32_t k = step; k < op->count; k += step) {
    names[count] = op->args[k - 1];
    fast_item(l, pc, count++, fast_pair(l, pc, k));
  }
  fast_room(l, pc, count);
  const FastWeb *d = fast_at(l, pc, 0);
  if (op->op == ZX_OP_OBJECT) {
    fast_record(l, d, pc, 0, names, count);
  } else {
    FastText made = fast_emit(
        l, "call ptr @zx_fast_list(ptr %%ctx, i32 %u, ptr null, i32 0, i32 %u)",
        ZX_SHAPE(ZX_LIST_KIND, count), (l->e->id + pc) % ZX_SHAPES);
    fast_made(l, d, ZX_ARRAY, made);
    fast_fill(l, made, pc, count);
  }
}

static void fast_indices(FastLoop *l, const uint32_t *words, uint32_t count) {
  FILE *body = l->e->out;
  l->e->out = l->out;
  index_operand(l->e, words, count);
  l->e->out = body;
}

/* The place of local variable N: in the frame of a loop, or in a leaf's own memory. */
static FastText fast_local(FastLoop *l, uint32_t n) {
  return fast_emit(l, "getelementptr %%Value, ptr %%locals, i32 %u", n);
}

/* Give the definition at PC a value from memory that others can change. */
static void fast_read(FastLoop *l, uint32_t pc, FastPair v) {
  const FastWeb *d = fast_at(l, pc, 0);
  if (d->cls != FAST_INT) {
    fast_set_pair(l, d, v);
    return;
  }
  fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_NUMBER));
  FastText x = fast_emit(l, "bitcast i64 %s to double", v.payload.s);
  x = fast_whole_of(l, x, d->wants & WANTS_SIGN);
  fprintf(l->out, "  store i32 %s, ptr %%w%u\n", x.s, fast_number(l, d));
}

static FastPair fast_parted(FastLoop *l, FastText both) {
  FastPair v;
  v.tag = fast_emit(l, "extractvalue {i32, i64} %s, 0", both.s);
  v.payload = fast_emit(l, "extractvalue {i32, i64} %s, 1", both.s);
  return v;
}

/* The place of a captured variable or one of a module, which PC reads or assigns. */
static FastText fast_place_of(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t read = op->op == ZX_OP_CAPTURE_GET || op->op == ZX_OP_GLOBAL_GET;
  uint32_t n = l->names++;
  if (op->op == ZX_OP_CAPTURE_GET || op->op == ZX_OP_CAPTURE_SET) {
    fprintf(l->out,
            "  %%place%u.v = call ptr @zx_capture_place(ptr %%callee, i32 %u)\n", n,
            op->args[read]);
    fast_check(l, fast_emit(l, "icmp ne ptr %%place%u.v, null", n));
  } else {
    fprintf(l->out, "  %%place%u.v = call ptr @zx_fast_variable(ptr %%ctx, ", n);
    fast_indices(l, op->args + read, 2);
    fputs(")\n", l->out);
  }
  return fast_text_of("%%place%u.v", n);
}

/* Assign a captured variable or one of a module, and remember what it held. */
static void fast_assign(FastLoop *l, uint32_t pc) {
  FastPair v = fast_pair(l, pc, l->f->code[pc].count - 1);
  FastText place = fast_place_of(l, pc);
  fast_remember(l, l->undos++, place, FAST_DENSE);
  FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", place.s);
  fprintf(l->out,
          "  store i32 %s, ptr %s, !tbaa !14\n  store i64 %s, ptr %s, !tbaa !14\n",
          v.tag.s, place.s, v.payload.s, at.s);
}

/* Read a variable where it is, because something in the loop can assign it. */
static void fast_reread(FastLoop *l, uint32_t pc) {
  FastText place = fast_place_of(l, pc);
  FastPair v;
  v.tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", place.s);
  place = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", place.s);
  v.payload = fast_emit(l, "load i64, ptr %s, !tbaa !14", place.s);
  fast_read(l, pc, v);
}

static void fast_closure(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t count = op->count - 2;
  char text[64];
  for (uint32_t k = 0; k < count; k++) {
    fast_item(l, pc, k, fast_pair(l, pc, k + 2));
  }
  fast_room(l, pc, count);
  const char *id = runtime_operand(l->out, l->e->calls, op->args[1], l->names++, text);
  FastText made = fast_emit(
      l, "call ptr @zx_fast_closure(ptr %%ctx, i32 %u, ptr null, i32 %s, i32 %u)",
      ZX_SHAPE(ZX_CLOSURE_KIND, count), id, (l->e->id + pc) % ZX_SHAPES);
  fast_made(l, fast_at(l, pc, 0), ZX_FUNCTION, made);
  fast_fill(l, made, pc, count);
}

/* Read, assign or capture a local variable. Its cell is made when a closure first
 * captures it, and holds the variable from then on. */
static void fast_variable(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  FastPair v;
  switch (op->op) {
  case ZX_OP_LOCAL_GET:
    fast_read(l, pc,
              fast_parted(l, fast_emit(l, "call {i32, i64} @zx_local_get(ptr %s)",
                                       fast_local(l, a[1]).s)));
    break;
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_LOCAL_SET:
    v = fast_pair(l, pc, 1);
    fprintf(l->out, "  call void @zx_local_%s(ptr %s, i32 %s, i64 %s)\n",
            op->op == ZX_OP_LOCAL_NEW ? "new" : "set", fast_local(l, a[0]).s, v.tag.s,
            v.payload.s);
    break;
  case ZX_OP_CELL_LOCAL:
    fast_made(l, fast_at(l, pc, 0), ZX_CELL,
              fast_emit(l, "call ptr @zx_local_cell(ptr %%ctx, ptr %s, i32 %u)",
                        fast_local(l, a[1]).s, (l->e->id + pc) % ZX_SHAPES));
    break;
  case ZX_OP_CELL_CAPTURE:
    v = fast_parted(l, fast_emit(l,
                                 "call {i32, i64} @zx_captured_cell(ptr %%callee, i32 "
                                 "%u)",
                                 a[1]));
    fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_CELL));
    fast_set_pair(l, fast_at(l, pc, 0), v);
    break;
  }
}

/* A function NAME that makes a value of TYPE from the free memory that the runner has
 * laid out, when shape SLOT knows WHAT and its NAMES. Otherwise the runner does. The
 * caller writes what the value holds. WORD is the function of a closure. */
static void fast_maker(FILE *out, const char *name, unsigned type,
                       const char *builtin) {
  fprintf(out,
          "define internal ptr @zx_fast_%s(ptr %%ctx, i32 %%what, ptr %%names, i32 "
          "%%word, i32 %%slot) noinline {\nentry:\n"
          "  %%kind = trunc i32 %%what to i16\n"
          "  %%count = lshr i32 %%what, 16\n"
          "  %%tp = getelementptr %%Context, ptr %%ctx, i32 0, i32 3\n"
          "  %%texts = load ptr, ptr %%tp\n"
          "  %%rp = getelementptr %%Texts, ptr %%texts, i32 0, i32 1\n"
          "  %%round = load i32, ptr %%rp\n"
          "  %%shape = getelementptr %%Texts, ptr %%texts, i32 0, i32 4, i32 %%slot\n"
          "  %%known = load ptr, ptr %%shape\n"
          "  %%kp = getelementptr %%Shape, ptr %%shape, i32 0, i32 3\n"
          "  %%made = load i32, ptr %%kp\n"
          "  %%op = getelementptr %%Shape, ptr %%shape, i32 0, i32 4\n"
          "  %%at = load i32, ptr %%op\n"
          "  %%x = icmp eq ptr %%known, %%names\n"
          "  %%y = icmp eq i32 %%made, %%what\n"
          "  %%z = icmp eq i32 %%at, %%round\n"
          "  %%xy = and i1 %%x, %%y\n  %%xyz = and i1 %%xy, %%z\n"
          "  br i1 %%xyz, label %%look, label %%slow, !prof !8\nlook:\n"
          "  %%up = getelementptr %%Shape, ptr %%shape, i32 0, i32 2\n"
          "  %%run = load ptr, ptr %%up\n"
          "  %%next = load ptr, ptr %%run\n"
          "  %%ep = getelementptr %%Run, ptr %%run, i32 0, i32 1\n"
          "  %%end = load ptr, ptr %%ep\n"
          "  %%room = icmp ne ptr %%next, %%end\n"
          "  br i1 %%room, label %%make, label %%slow, !prof !8\nmake:\n",
          name);
  fprintf(out,
          "  %%sp = getelementptr %%Run, ptr %%run, i32 0, i32 3\n"
          "  %%stride = load ptr, ptr %%sp\n"
          "  %%by = ptrtoint ptr %%stride to i64\n"
          "  %%after = getelementptr i8, ptr %%next, i64 %%by\n"
          "  store ptr %%after, ptr %%run\n"
          "  %%gp = getelementptr %%Run, ptr %%run, i32 0, i32 2\n"
          "  %%page = load ptr, ptr %%gp\n"
          "  store ptr %%page, ptr %%next\n"
          "  %%h = getelementptr %%Slot, ptr %%next, i32 1\n"
          "  store ptr null, ptr %%h\n"
          "  %%h1 = getelementptr %%Fixed, ptr %%h, i32 0, i32 1\n"
          "  store i16 %u, ptr %%h1\n"
          "  %%h2 = getelementptr %%Fixed, ptr %%h, i32 0, i32 2\n"
          "  store i16 %s, ptr %%h2\n"
          "  %%h3 = getelementptr %%Fixed, ptr %%h, i32 0, i32 3\n"
          "  store i32 %%word, ptr %%h3\n"
          "  %%n = inttoptr i32 %%count to ptr\n"
          "  %%h4 = getelementptr %%Fixed, ptr %%h, i32 0, i32 4\n"
          "  store ptr %%n, ptr %%h4\n"
          "  %%h5 = getelementptr %%Fixed, ptr %%h, i32 0, i32 5\n"
          "  store ptr %%n, ptr %%h5\n"
          "  %%h6 = getelementptr %%Fixed, ptr %%h, i32 0, i32 6\n"
          "  store ptr null, ptr %%h6\n"
          "  %%items = getelementptr %%Fixed, ptr %%h, i32 0, i32 10\n"
          "  %%h7 = getelementptr %%Fixed, ptr %%h, i32 0, i32 7\n"
          "  store ptr %%items, ptr %%h7\n"
          "  %%np = getelementptr %%Shape, ptr %%shape, i32 0, i32 1\n"
          "  %%keys = load ptr, ptr %%np\n"
          "  %%h8 = getelementptr %%Fixed, ptr %%h, i32 0, i32 8\n"
          "  store ptr %%keys, ptr %%h8\n"
          "  %%h9 = getelementptr %%Fixed, ptr %%h, i32 0, i32 9\n"
          "  store ptr null, ptr %%h9\n"
          "  ret ptr %%h\nslow:\n"
          "  %%new = call ptr @zx_ir_made(ptr %%ctx, i32 %%what, ptr %%names, "
          "i32 %%word, i32 %%slot)\n"
          "  ret ptr %%new\n}\n",
          type, builtin);
}

static void fast_makers(FILE *out) {
  _Static_assert(sizeof(ZxRun) == 4 * sizeof(void *) &&
                     offsetof(ZxShape, what) == 3 * sizeof(void *) &&
                     offsetof(ZxHeap, mark) == offsetof(ZxHeap, keys) + sizeof(void *),
                 "update the LLVM code that makes values");
  char closure[16];
  snprintf(closure, sizeof closure, "%d", ZX_HEAP_CLOSURE);
  fputs("%Slot = type {double}\n"
        "%Fixed = type {ptr, i16, i16, i32, ptr, ptr, ptr, ptr, ptr, ptr, "
        "[0 x %Value]}\n",
        out);
  fast_maker(out, "record", ZX_OBJECT, "%kind");
  fast_maker(out, "list", ZX_ARRAY, "0");
  fast_maker(out, "closure", ZX_FUNCTION, closure);
  fast_maker(out, "cell", ZX_CELL, "0");
  /* A captured local variable lives in its cell, which its slot then names. */
  fprintf(out,
          "define internal {i32, i64} @zx_local_get(ptr %%slot) alwaysinline {\n"
          "entry:\n"
          "  %%own.tag = load i32, ptr %%slot, !tbaa !14\n"
          "  %%pp = getelementptr %%Value, ptr %%slot, i32 0, i32 1\n"
          "  %%own.bits = load i64, ptr %%pp, !tbaa !14\n"
          "  %%boxed = icmp eq i32 %%own.tag, %d\n"
          "  br i1 %%boxed, label %%cell, label %%done\ncell:\n"
          "  %%heap = inttoptr i64 %%own.bits to ptr\n"
          "  %%ip = getelementptr %%Heap, ptr %%heap, i32 0, i32 7\n"
          "  %%item = load ptr, ptr %%ip, !tbaa !10\n"
          "  %%tag = load i32, ptr %%item, !tbaa !14\n"
          "  %%bp = getelementptr %%Value, ptr %%item, i32 0, i32 1\n"
          "  %%bits = load i64, ptr %%bp, !tbaa !14\n"
          "  br label %%done\ndone:\n"
          "  %%t = phi i32 [%%own.tag, %%entry], [%%tag, %%cell]\n"
          "  %%b = phi i64 [%%own.bits, %%entry], [%%bits, %%cell]\n"
          "  %%r = insertvalue {i32, i64} poison, i32 %%t, 0\n"
          "  %%s = insertvalue {i32, i64} %%r, i64 %%b, 1\n"
          "  ret {i32, i64} %%s\n}\n"
          "define internal void @zx_local_new(ptr %%slot, i32 %%tag, i64 %%bits) "
          "alwaysinline {\n"
          "  store i32 %%tag, ptr %%slot, !tbaa !14\n"
          "  %%p = getelementptr %%Value, ptr %%slot, i32 0, i32 1\n"
          "  store i64 %%bits, ptr %%p, !tbaa !14\n  ret void\n}\n"
          "define internal void @zx_local_set(ptr %%slot, i32 %%tag, i64 %%bits) "
          "alwaysinline {\nentry:\n"
          "  %%own = load i32, ptr %%slot, !tbaa !14\n"
          "  %%boxed = icmp eq i32 %%own, %d\n"
          "  br i1 %%boxed, label %%cell, label %%plain\nplain:\n"
          "  call void @zx_local_new(ptr %%slot, i32 %%tag, i64 %%bits)\n"
          "  ret void\ncell:\n"
          "  %%pp = getelementptr %%Value, ptr %%slot, i32 0, i32 1\n"
          "  %%address = load i64, ptr %%pp, !tbaa !14\n"
          "  %%heap = inttoptr i64 %%address to ptr\n"
          "  %%ip = getelementptr %%Heap, ptr %%heap, i32 0, i32 7\n"
          "  %%item = load ptr, ptr %%ip, !tbaa !10\n"
          "  call void @zx_local_new(ptr %%item, i32 %%tag, i64 %%bits)\n"
          "  ret void\n}\n",
          ZX_BOXED_LOCAL, ZX_BOXED_LOCAL);
  fprintf(out,
          "define internal ptr @zx_local_cell(ptr %%ctx, ptr %%slot, i32 %%shape) "
          "alwaysinline {\nentry:\n"
          "  %%tag = load i32, ptr %%slot, !tbaa !14\n"
          "  %%pp = getelementptr %%Value, ptr %%slot, i32 0, i32 1\n"
          "  %%bits = load i64, ptr %%pp, !tbaa !14\n"
          "  %%boxed = icmp eq i32 %%tag, %d\n"
          "  br i1 %%boxed, label %%have, label %%make\nhave:\n"
          "  %%cell = inttoptr i64 %%bits to ptr\n  ret ptr %%cell\nmake:\n"
          "  %%made = call ptr @zx_fast_cell(ptr %%ctx, i32 %u, ptr null, i32 0, i32 "
          "%%shape)\n"
          "  %%none = icmp eq ptr %%made, null\n"
          "  br i1 %%none, label %%later, label %%fill\nlater:\n  ret ptr null\n"
          "fill:\n"
          "  %%item = getelementptr %%Fixed, ptr %%made, i32 0, i32 10\n"
          "  call void @zx_local_new(ptr %%item, i32 %%tag, i64 %%bits)\n"
          "  %%address = ptrtoint ptr %%made to i64\n"
          "  call void @zx_local_new(ptr %%slot, i32 %d, i64 %%address)\n"
          "  ret ptr %%made\n}\n"
          "define internal {i32, i64} @zx_captured_cell(ptr %%callee, i32 %%n) "
          "alwaysinline {\n"
          "  %%p = getelementptr %%Value, ptr %%callee, i32 0, i32 1\n"
          "  %%closure = load ptr, ptr %%p\n"
          "  %%ip = getelementptr %%Heap, ptr %%closure, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%item = getelementptr %%Value, ptr %%items, i32 %%n\n"
          "  %%tag = load i32, ptr %%item\n"
          "  %%bp = getelementptr %%Value, ptr %%item, i32 0, i32 1\n"
          "  %%bits = load i64, ptr %%bp\n"
          "  %%r = insertvalue {i32, i64} poison, i32 %%tag, 0\n"
          "  %%s = insertvalue {i32, i64} %%r, i64 %%bits, 1\n"
          "  ret {i32, i64} %%s\n}\n",
          ZX_BOXED_LOCAL, ZX_SHAPE(ZX_CELL_KIND, 1), ZX_BOXED_LOCAL);
}
#endif
