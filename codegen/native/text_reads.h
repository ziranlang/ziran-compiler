/* Reads of a text without a call: a unit or letter at an index inside it. A method is
 * read this way only while the runner knows that nothing replaced it; see ZxTexts.
 * Anything else takes the ordinary operation. */
static void text_helpers(FILE *out) {
  _Static_assert(offsetof(ZxNativeContext, texts) ==
                         offsetof(ZxNativeContext, modules) + sizeof(void *) &&
                     offsetof(ZxTexts, methods) == 0 && offsetof(ZxTexts, round) == 4 &&
                     offsetof(ZxTexts, letters) == 8 && ZX_SIZE_CLASSES == 64 &&
                     ZX_SHAPES == 64,
                 "update the LLVM layout of the texts");
  fprintf(out,
          "define internal i1 @zx_text_method(ptr %%ctx, i32 %%bit) alwaysinline {\n"
          "  %%p = getelementptr %%Context, ptr %%ctx, i32 0, i32 3\n"
          "  %%texts = load ptr, ptr %%p\n"
          "  %%methods = load i32, ptr %%texts\n"
          "  %%both = and i32 %%methods, %%bit\n"
          "  %%known = icmp ne i32 %%both, 0\n"
          "  ret i1 %%known\n}\n"
          "define internal i1 @zx_text_code(ptr %%base, ptr %%key, ptr %%dst, i1 "
          "%%point) alwaysinline {\n"
          "entry:\n"
          "  %%unit = call i32 @zx_string_unit(ptr %%base, ptr %%key)\n"
          "  %%high = and i32 %%unit, 64512\n"
          "  %%lead = icmp eq i32 %%high, 55296\n"
          "  %%pair = and i1 %%lead, %%point\n"
          "  %%inside = icmp sge i32 %%unit, 0\n"
          "  %%single = xor i1 %%pair, true\n"
          "  %%ok = and i1 %%inside, %%single\n"
          "  br i1 %%ok, label %%hit, label %%miss\n"
          "hit:\n"
          "  %%n = uitofp i32 %%unit to double\n"
          "  %%payload = getelementptr %%Value, ptr %%dst, i32 0, i32 1\n"
          "  store i32 %u, ptr %%dst\n"
          "  store double %%n, ptr %%payload\n"
          "  ret i1 true\n"
          "miss:\n  ret i1 false\n}\n",
          ZX_NUMBER);
  fprintf(out,
          "define internal i1 @zx_text_letter(ptr %%ctx, ptr %%base, ptr %%key, ptr "
          "%%dst) alwaysinline {\n"
          "  %%unit = call i32 @zx_string_unit(ptr %%base, ptr %%key)\n"
          "  %%hit = call i1 @zx_text_of_unit(ptr %%ctx, i32 %%unit, ptr %%dst)\n"
          "  ret i1 %%hit\n}\n"
          "define internal i1 @zx_text_of_unit(ptr %%ctx, i32 %%unit, ptr %%dst) "
          "alwaysinline {\n"
          "  %%ascii = icmp ult i32 %%unit, 128\n"
          "  br i1 %%ascii, label %%letter, label %%miss\n"
          "letter:\n"
          "  %%p = getelementptr %%Context, ptr %%ctx, i32 0, i32 3\n"
          "  %%texts = load ptr, ptr %%p\n"
          "  %%lp = getelementptr %%Texts, ptr %%texts, i32 0, i32 2, i32 %%unit\n"
          "  %%text = load ptr, ptr %%lp\n"
          "  %%made = icmp ne ptr %%text, null\n"
          "  br i1 %%made, label %%hit, label %%miss\n"
          "hit:\n"
          "  %%payload = getelementptr %%Value, ptr %%dst, i32 0, i32 1\n"
          "  store i32 %u, ptr %%dst\n"
          "  store ptr %%text, ptr %%payload\n"
          "  ret i1 true\n"
          "miss:\n  ret i1 false\n}\n",
          ZX_STRING);
  /* Compares two texts, or for equality two plain values, by the selector OP of ARITH.
   * Refuses other operands. */
  fprintf(
      out,
      "define internal i1 @zx_texts_compare(ptr %%a, ptr %%b, ptr %%d, i32 %%op) {\n"
      "entry:\n"
      "  %%ta = load i32, ptr %%a\n"
      "  %%tb = load i32, ptr %%b\n"
      "  %%sa = icmp eq i32 %%ta, %u\n"
      "  %%sb = icmp eq i32 %%tb, %u\n"
      "  %%both = and i1 %%sa, %%sb\n"
      "  br i1 %%both, label %%texts, label %%values\n"
      "values:\n"
      "  %%whether = icmp ult i32 %%op, 8\n"
      "  %%za = icmp ule i32 %%ta, %u\n"
      "  %%zb = icmp ule i32 %%tb, %u\n"
      "  %%plain = and i1 %%za, %%zb\n"
      "  %%decided = and i1 %%whether, %%plain\n"
      "  br i1 %%decided, label %%kinds, label %%miss\n"
      "miss:\n  ret i1 false\n"
      "kinds:\n"
      "  %%alike = icmp eq i32 %%ta, %%tb\n"
      "  br i1 %%alike, label %%payload, label %%apart\n"
      "apart:\n  br label %%done\n"
      "payload:\n"
      "  %%xap = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
      "  %%xbp = getelementptr %%Value, ptr %%b, i32 0, i32 1\n"
      "  %%xad = load double, ptr %%xap\n"
      "  %%xbd = load double, ptr %%xbp\n"
      "  %%xaw = load ptr, ptr %%xap\n"
      "  %%xbw = load ptr, ptr %%xbp\n"
      "  %%heaps = icmp eq ptr %%xaw, %%xbw\n"
      "  %%numbers = fcmp oeq double %%xad, %%xbd\n"
      "  %%number = icmp ule i32 %%ta, %u\n"
      "  %%none = icmp eq i32 %%ta, %u\n"
      "  %%null = icmp eq i32 %%ta, %u\n"
      "  %%empty2 = or i1 %%none, %%null\n"
      "  %%by = select i1 %%number, i1 %%numbers, i1 %%heaps\n"
      "  %%match = select i1 %%empty2, i1 true, i1 %%by\n"
      "  %%unlike = select i1 %%match, i32 0, i32 1\n"
      "  br label %%done\n",
      ZX_STRING, ZX_STRING, ZX_NULL, ZX_NULL, ZX_BOOLEAN, ZX_VOID, ZX_NULL);
  fputs(
      "texts:\n"
      "  %pa = getelementptr %Value, ptr %a, i32 0, i32 1\n"
      "  %pb = getelementptr %Value, ptr %b, i32 0, i32 1\n"
      "  %ha = load ptr, ptr %pa\n"
      "  %hb = load ptr, ptr %pb\n"
      "  %same = icmp eq ptr %ha, %hb\n"
      "  br i1 %same, label %done, label %lengths\n"
      "lengths:\n"
      "  %la = getelementptr %Heap, ptr %ha, i32 0, i32 4\n"
      "  %lb = getelementptr %Heap, ptr %hb, i32 0, i32 4\n"
      "  %na = load ptr, ptr %la\n"
      "  %nb = load ptr, ptr %lb\n"
      "  %equality = icmp ult i32 %op, 8\n"
      "  %differ = icmp ne ptr %na, %nb\n"
      "  %unequal = and i1 %equality, %differ\n"
      "  br i1 %unequal, label %done, label %first\n"
      "first:\n"
      "  %ea = icmp eq ptr %na, null\n"
      "  %eb = icmp eq ptr %nb, null\n"
      "  %empty = or i1 %ea, %eb\n"
      "  br i1 %empty, label %all, label %units\n"
      "units:\n"
      "  %ua = getelementptr %Heap, ptr %ha, i32 0, i32 6\n"
      "  %ub = getelementptr %Heap, ptr %hb, i32 0, i32 6\n"
      "  %xa = load ptr, ptr %ua\n"
      "  %xb = load ptr, ptr %ub\n"
      "  %fa = load i16, ptr %xa\n"
      "  %fb = load i16, ptr %xb\n"
      "  %wa = zext i16 %fa to i32\n"
      "  %wb = zext i16 %fb to i32\n"
      "  %gap = sub i32 %wa, %wb\n"
      "  %start = icmp eq i32 %gap, 0\n"
      "  br i1 %start, label %all, label %done\n"
      "all:\n"
      "  %whole = call i32 @zx_ir_text_order(ptr %a, ptr %b)\n"
      "  br label %done\n"
      "done:\n"
      "  %order = phi i32 [0, %texts], [1, %lengths], [%gap, %units], [%whole, %all], "
      "[1, %apart], [%unlike, %payload]\n"
      "  switch i32 %op, label %ge [i32 6, label %eq i32 7, label %ne i32 8, label %lt "
      "i32 9, label %le i32 10, label %gt]\n"
      "eq:\n  %r6 = icmp eq i32 %order, 0\n  br label %store\n"
      "ne:\n  %r7 = icmp ne i32 %order, 0\n  br label %store\n"
      "lt:\n  %r8 = icmp slt i32 %order, 0\n  br label %store\n"
      "le:\n  %r9 = icmp sle i32 %order, 0\n  br label %store\n"
      "gt:\n  %r10 = icmp sgt i32 %order, 0\n  br label %store\n"
      "ge:\n  %r11 = icmp sge i32 %order, 0\n  br label %store\n"
      "store:\n"
      "  %r = phi i1 [%r6, %eq], [%r7, %ne], [%r8, %lt], [%r9, %le], [%r10, %gt], "
      "[%r11, %ge]\n"
      "  %bool = uitofp i1 %r to double\n"
      "  %dx = getelementptr %Value, ptr %d, i32 0, i32 1\n",
      out);
  fprintf(
      out,
      "  store i32 %u, ptr %%d\n  store double %%bool, ptr %%dx\n  ret i1 true\n}\n",
      ZX_BOOLEAN);
}

static int named_text(const ZxHeap *text, const char *name) {
  size_t at = 0;
  while (at < text->length && (unsigned char)name[at] == text->text[at]) {
    at++;
  }
  return at == text->length && !name[at];
}

/* The operation behind the method called NAME that compiled code can do in place. */
static uint32_t text_method(const NativeCalls *calls, uint32_t name) {
  static const struct {
    const char *name;
    uint32_t bit;
  } methods[] = {{"charCodeAt", ZX_TEXT_UNIT}, {"charAt", ZX_TEXT_LETTER},
                 {"at", ZX_TEXT_AT},           {"codePointAt", ZX_TEXT_POINT},
                 {"slice", ZX_TEXT_SLICE},     {"substring", ZX_TEXT_SPAN}};

  if (name >= calls->program->string_count) {
    return 0;
  }
  const ZxHeap *text = calls->program->strings[name].heap;
  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (named_text(text, methods[i].name)) {
      return methods[i].bit;
    }
  }
  return 0;
}

/* The operation of a Map or Set called NAME, by its place in the runner's list, or
 * -1. */
static int table_name(const NativeCalls *calls, uint32_t name) {
  static const char *const names[ZX_TABLE_OPERATIONS] = {"get", "set", "add", "has",
                                                         "delete"};
  if (!calls || !calls->program || name >= calls->program->string_count) {
    return -1;
  }
  const ZxHeap *text = calls->program->strings[name].heap;
  for (int i = 0; i < ZX_TABLE_OPERATIONS; i++) {
    if (named_text(text, names[i])) {
      return i;
    }
  }
  return -1;
}

/* The search in a text called NAME, or -1. */
static int search_name(const NativeCalls *calls, uint32_t name) {
  static const char *const names[] = {"indexOf", "lastIndexOf", "includes",
                                      "startsWith", "endsWith"};
  if (name >= calls->program->string_count) {
    return -1;
  }
  const ZxHeap *text = calls->program->strings[name].heap;
  for (int i = 0; i <= ZX_SEARCH_ENDS; i++) {
    if (named_text(text, names[i])) {
      return i;
    }
  }
  return -1;
}

/* What it takes: set a key and a value, the others a key. */
static int table_takes(int operation, uint32_t arguments) {
  return operation >= 0 && arguments == (operation == 1 ? 2u : 1u);
}

/* Both take the join from a hit, and leave the block of the ordinary operation open. */
static void text_miss(Emitter *e, uint32_t pc) {
  fprintf(e->out, "  br i1 %%read%u, label %%join%u, label %%dyn%u\ndyn%u:\n", pc, pc,
          pc, pc);
  if (e->line) {
    emit_line_call(e);
  }
}

/* A call of slice or substring with one or two arguments. */
static void text_part_call(Emitter *e, const ZxInstruction *op, uint32_t pc,
                           uint32_t bit) {
  const uint32_t *a = op->args;
  address(e, pc, "base", a[1]);
  address(e, pc, "from", a[3]);
  if (op->count == 5) {
    address(e, pc, "to", a[4]);
  }
  address(e, pc, "reg", a[0]);
  fprintf(
      e->out,
      "  %%part%u = call i32 @zx_ir_text_part(ptr %%ctx, ptr %%reg%u, ptr %%base%u, "
      "ptr %%from%u, ptr ",
      pc, pc, pc, pc);
  if (op->count == 5) {
    fprintf(e->out, "%%to%u", pc);
  } else {
    fputs("null", e->out);
  }
  fprintf(e->out, ", i32 %u)\n  %%read%u = icmp ne i32 %%part%u, 0\n", bit, pc, pc);
}

/* Reads the function of an operation of a Map or Set, before the read of any value. */
static void table_read(Emitter *e, const ZxInstruction *op, uint32_t pc,
                       int operation) {
  const uint32_t *a = op->args;
  address(e, pc, "tbase", a[1]);
  address(e, pc, "treg", a[0]);
  fprintf(e->out,
          "  %%ttag%u = load i32, ptr %%tbase%u\n"
          "  %%thost%u = icmp eq i32 %%ttag%u, %u\n"
          "  br i1 %%thost%u, label %%table%u, label %%value%u\ntable%u:\n"
          "  %%kept%u = call i32 @zx_ir_table_method(ptr %%ctx, ptr %%treg%u, ptr "
          "%%tbase%u, i32 %d)\n"
          "  %%tknown%u = icmp ne i32 %%kept%u, 0\n"
          "  br i1 %%tknown%u, label %%tableend%u, label %%value%u\nvalue%u:\n",
          pc, pc, pc, pc, ZX_USERDATA, pc, pc, pc, pc, pc, pc, pc, operation, pc, pc,
          pc, pc, pc, pc);
}

/* Calls the function that table_read gave without collecting its arguments. OP is the
 * array of them; see method_call. Leaves the block of the ordinary call open. */
static int table_apply_call(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  const ZxInstruction *call = op + 2;
  int operation = (int)get_fact(e, call->args[2]).table - 1;
  if (!table_takes(operation, op->count - 1)) {
    return 0;
  }
  address(e, pc, "callee", call->args[2]);
  address(e, pc, "base", call->args[3]);
  fprintf(e->out,
          "  %%ttag%u = load i32, ptr %%base%u\n"
          "  %%thost%u = icmp eq i32 %%ttag%u, %u\n"
          "  br i1 %%thost%u, label %%apply%u, label %%dyn%u\napply%u:\n",
          pc, pc, pc, pc, ZX_USERDATA, pc, pc, pc, pc);
  address(e, pc, "key", op->args[1]);
  if (operation == 1) {
    address(e, pc, "more", op->args[2]);
  }
  address(e, pc, "reg", call->args[0]);
  fprintf(e->out,
          "  %%table%u = call i32 @zx_ir_table_apply(ptr %%ctx, ptr %%reg%u, ptr "
          "%%callee%u, ptr %%base%u, ptr %%key%u, ptr ",
          pc, pc, pc, pc, pc);
  if (operation == 1) {
    fprintf(e->out, "%%more%u", pc);
  } else {
    fputs("null", e->out);
  }
  fprintf(e->out, ", i32 %d)\n  %%read%u = icmp ne i32 %%table%u, 0\n", operation, pc,
          pc);
  text_miss(e, pc);
  return 1;
}

/* FUNCTION is the runner's, for a call of the method with one or two arguments. */
static void method_entry_call(Emitter *e, const ZxInstruction *op, uint32_t pc,
                              const char *function, int operation) {
  const uint32_t *a = op->args;
  address(e, pc, "base", a[1]);
  address(e, pc, "key", a[3]);
  if (op->count == 5) {
    address(e, pc, "more", a[4]);
  }
  address(e, pc, "reg", a[0]);
  fprintf(e->out,
          "  %%table%u = call i32 @%s(ptr %%ctx, ptr %%reg%u, ptr %%base%u, "
          "ptr %%key%u, ptr ",
          pc, function, pc, pc, pc);
  if (op->count == 5) {
    fprintf(e->out, "%%more%u", pc);
  } else {
    fputs("null", e->out);
  }
  fprintf(e->out, ", i32 %d)\n  %%read%u = icmp ne i32 %%table%u, 0\n", operation, pc,
          pc);
  text_miss(e, pc);
  slow_operation(e, op);
  fprintf(e->out, "  br label %%join%u\njoin%u:\n", pc, pc);
  clear_fact(e, a[0]);
}

/* Texts and numbers as one text, which is what a template is. */
static void text_concat_call(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  const ZxInstruction *wire = frame_operands(e, op);
  uint32_t words = operands(e, wire);
  address(e, pc, "base", op->args[1]);
  address(e, pc, "reg", op->args[0]);
  fprintf(
      e->out,
      "  %%whole%u = call i32 @zx_ir_text_concat(ptr %%ctx, ptr %%reg%u, ptr "
      "%%base%u, ptr %%regs, ptr getelementptr (i32, ptr @args%u, i32 %u), i32 %u)\n",
      pc, pc, pc, e->id, words + 3, op->count - 3);
  fprintf(e->out, "  %%read%u = icmp ne i32 %%whole%u, 0\n", pc, pc);
  text_miss(e, pc);
  slow_operation(e, op);
  fprintf(e->out, "  br label %%join%u\njoin%u:\n", pc, pc);
  clear_fact(e, op->args[0]);
}

static void text_method_call(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  const uint32_t *a = op->args;
  uint32_t bit = (op->count == 4 || op->count == 5) && !e->storage_path
                     ? text_method(e->calls, a[2])
                     : 0;
  int part = (bit & (ZX_TEXT_SLICE | ZX_TEXT_SPAN)) != 0;
  if (op->count == 5 && !part) {
    bit = 0;
  }
  int table = bit || e->storage_path ? -1 : table_name(e->calls, a[2]);
  if (!e->storage_path && op->count > 3 && a[2] < e->calls->program->string_count &&
      named_text(e->calls->program->strings[a[2]].heap, "concat")) {
    text_concat_call(e, op, pc);
    return;
  }
  if (table_takes(table, op->count - 3)) {
    method_entry_call(e, op, pc, "zx_ir_table", table);
    return;
  }
  int search = bit || e->storage_path || op->count < 4 || op->count > 5
                   ? -1
                   : search_name(e->calls, a[2]);
  if (search >= 0) {
    method_entry_call(e, op, pc, "zx_ir_text_search", search);
    return;
  }
  RegFact key = bit ? get_fact(e, a[3]) : (RegFact){0};
  if (!bit || (key.known && key.tag != ZX_NUMBER)) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, a[0]);
    return;
  }
  if (part) {
    text_part_call(e, op, pc, bit);
    text_miss(e, pc);
    slow_operation(e, op);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
    clear_fact(e, a[0]);
    return;
  }
  e->uses_dense_slot = 1;
  address(e, pc, "base", a[1]);
  address(e, pc, "key", a[3]);
  address(e, pc, "reg", a[0]);
  fprintf(out,
          "  %%place%u = call i1 @zx_text_method(ptr %%ctx, i32 %u)\n"
          "  br i1 %%place%u, label %%text%u, label %%dyn%u\ntext%u:\n",
          pc, bit, pc, pc, pc, pc);
  if (bit & (ZX_TEXT_UNIT | ZX_TEXT_POINT)) {
    fprintf(
        out,
        "  %%read%u = call i1 @zx_text_code(ptr %%base%u, ptr %%key%u, ptr %%reg%u, "
        "i1 %s)\n",
        pc, pc, pc, pc, bit == ZX_TEXT_POINT ? "true" : "false");
  } else {
    fprintf(
        out,
        "  %%read%u = call i1 @zx_text_letter(ptr %%ctx, ptr %%base%u, ptr %%key%u, "
        "ptr %%reg%u)\n",
        pc, pc, pc, pc);
  }
  text_miss(e, pc);
  slow_operation(e, op);
  fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  clear_fact(e, a[0]);
}
