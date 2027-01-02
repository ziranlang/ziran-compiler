/* A record's own field, read or written where it was found the last time at
 * the same instruction. Only records without a side index qualify: a record
 * with descriptors, accessors, a parent of its own or a frozen state always
 * has one. The key must be the very string found at the remembered position,
 * or a short search finds it again for the next time; anything else takes the
 * general path. A hit therefore does what the general read or write does for
 * an existing data field, which is to read or replace its value. */

/* Records with more fields than this take the general path when a key moves. */
enum { FIELD_SLOT_SEARCH = 16 };

/* The definition of @zx_field_slot, after the ZxHeap prefix with its keys. */
static void field_slot(FILE *out) {
  _Static_assert(offsetof(ZxHeap, data) == 3 * sizeof(void *) + 8 &&
                     offsetof(ZxHeap, items) == 4 * sizeof(void *) + 8 &&
                     offsetof(ZxHeap, keys) == 5 * sizeof(void *) + 8,
                 "update the LLVM record prefix for this heap layout");
  fputs("%Record = type {ptr, i16, i16, i32, ptr, ptr, ptr, ptr, ptr}\n"
        "define internal ptr @zx_field_slot(ptr %base, ptr %key, ptr %cache, "
        "i1 %store) "
        "alwaysinline {\n"
        "entry:\n"
        "  %tag = load i32, ptr %base\n"
        "  %ktag = load i32, ptr %key\n",
        out);
  fprintf(out,
          "  %%record = icmp eq i32 %%tag, %u\n"
          "  %%text = icmp eq i32 %%ktag, %u\n",
          ZX_OBJECT, ZX_STRING);
  fprintf(out,
          "  %%tags = and i1 %%record, %%text\n"
          "  br i1 %%tags, label %%shape, label %%miss\n"
          "shape:\n"
          "  %%hp = getelementptr %%Value, ptr %%base, i32 0, i32 1\n"
          "  %%h = load ptr, ptr %%hp\n"
          "  %%dp = getelementptr %%Record, ptr %%h, i32 0, i32 6\n"
          "  %%data = load ptr, ptr %%dp\n"
          "  %%none = icmp eq ptr %%data, null\n"
          "  %%bp = getelementptr %%Record, ptr %%h, i32 0, i32 2\n"
          "  %%kind = load i16, ptr %%bp\n"
          "  %%numbers = icmp sge i16 %%kind, %u\n"
          "  %%holds = and i1 %%numbers, %%store\n"
          "  %%plain = select i1 %%holds, i1 false, i1 %%none\n"
          "  br i1 %%plain, label %%probe, label %%miss\n"
          "probe:\n"
          "  %%kp = getelementptr %%Value, ptr %%key, i32 0, i32 1\n"
          "  %%name = load ptr, ptr %%kp\n"
          "  %%lp = getelementptr %%Record, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  %%kyp = getelementptr %%Record, ptr %%h, i32 0, i32 8\n"
          "  %%keys = load ptr, ptr %%kyp\n"
          "  %%c = load atomic i32, ptr %%cache monotonic, align 4\n"
          "  %%at = zext i32 %%c to i64\n"
          "  %%inside = icmp ult i64 %%at, %%length\n"
          "  br i1 %%inside, label %%check, label %%search\n"
          "check:\n"
          "  %%cp = getelementptr %%Value, ptr %%keys, i64 %%at, i32 1\n"
          "  %%cached = load ptr, ptr %%cp\n"
          "  %%same = icmp eq ptr %%cached, %%name\n"
          "  br i1 %%same, label %%hit, label %%search\n"
          "search:\n"
          "  %%few = icmp ule i64 %%length, %u\n"
          "  br i1 %%few, label %%scan, label %%miss\n"
          "scan:\n"
          "  %%j = phi i64 [0, %%search], [%%next, %%step]\n"
          "  %%more = icmp ult i64 %%j, %%length\n"
          "  br i1 %%more, label %%compare, label %%miss\n"
          "compare:\n"
          "  %%jp = getelementptr %%Value, ptr %%keys, i64 %%j, i32 1\n"
          "  %%candidate = load ptr, ptr %%jp\n"
          "  %%found = icmp eq ptr %%candidate, %%name\n"
          "  br i1 %%found, label %%remember, label %%step\n"
          "step:\n"
          "  %%next = add i64 %%j, 1\n"
          "  br label %%scan\n"
          "remember:\n"
          "  %%position = trunc i64 %%j to i32\n"
          "  store atomic i32 %%position, ptr %%cache monotonic, align 4\n"
          "  br label %%hit\n"
          "hit:\n"
          "  %%index = phi i64 [%%at, %%check], [%%j, %%remember]\n"
          "  %%ip = getelementptr %%Record, ptr %%h, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%slot = getelementptr %%Value, ptr %%items, i64 %%index\n"
          "  ret ptr %%slot\n"
          "miss:\n"
          "  ret ptr null\n"
          "}\n",
          ZX_NUMBER_KINDS, FIELD_SLOT_SEARCH);
  /* GET is (result, record, key) and SET (record, key, value). */
  for (int read = 1; read >= 0; read--) {
    fprintf(out,
            "define internal void @zx_field_%s(ptr %%ctx, ptr %%regs, ptr %%args, "
            "i32 "
            "%%count, ptr %%cache) noinline {\n"
            "entry:\n"
            "  %%w0 = load i32, ptr %%args\n"
            "  %%p1 = getelementptr i32, ptr %%args, i32 1\n"
            "  %%w1 = load i32, ptr %%p1\n"
            "  %%p2 = getelementptr i32, ptr %%args, i32 2\n"
            "  %%w2 = load i32, ptr %%p2\n"
            "  %%r0 = getelementptr %%Value, ptr %%regs, i32 %%w0\n"
            "  %%r1 = getelementptr %%Value, ptr %%regs, i32 %%w1\n"
            "  %%r2 = getelementptr %%Value, ptr %%regs, i32 %%w2\n"
            "  %%slot = call ptr @zx_field_slot(ptr %%%s, ptr %%%s, ptr %%cache, "
            "i1 %s)\n"
            "  %%ok = icmp ne ptr %%slot, null\n"
            "  br i1 %%ok, label %%hit, label %%general\n"
            "hit:\n"
            "  call void @zx_value_copy(ptr %%%s, ptr %%%s)\n"
            "  ret void\n"
            "general:\n"
            "  call void @zx_op_%s(ptr %%ctx, ptr %%args, i32 %%count)\n"
            "  ret void\n"
            "}\n",
            read ? "get" : "set", read ? "r1" : "r0", read ? "r2" : "r1",
            read ? "false" : "true", read ? "r0" : "slot", read ? "slot" : "r2",
            read ? "GET" : "SET");
  }
}

/* Whether GET or SET at PC can try the remembered field first: its key is a
 * text constant other than __proto__, whose write and read have their own
 * meaning even for a record without an index. */
static int field_site(const Emitter *e, uint32_t key) {
  const ZxProgram *p = e->calls ? e->calls->program : NULL;
  RegFact fact = get_fact(e, key);
  if (!p || !fact.text || fact.text - 1 >= p->string_count) {
    return 0;
  }
  static const uint16_t proto[] = {'_', '_', 'p', 'r', 'o', 't', 'o', '_', '_'};
  const ZxHeap *text = p->strings[fact.text - 1].heap;
  return text->length != sizeof proto / sizeof *proto ||
         memcmp(text->text, proto, sizeof proto);
}

/* The general GET or SET at PC, through a helper that tries the remembered
 * field first. The call has the size of the general one. */
static void field_access(Emitter *e, const ZxInstruction *op, uint32_t pc, int read) {
  if (e->field_count == e->field_capacity) {
    e->field_capacity = e->field_capacity ? 2 * e->field_capacity : 8;
    e->field_sites =
        realloc(e->field_sites, e->field_capacity * sizeof *e->field_sites);
    if (!e->field_sites) {
      zx_error("out of memory");
    }
  }
  e->field_sites[e->field_count++] = pc;
  e->uses_dense_slot = 1;
  runtime_runs(e);
  const ZxInstruction *wire = frame_operands(e, op);
  fprintf(e->out,
          "  call void @zx_field_%s(ptr %%ctx, ptr %%regs, ptr getelementptr "
          "(i32, ptr "
          "@args%u, i32 %u), i32 %u, ptr @field_slot_%u_%u)\n",
          read ? "get" : "set", e->id, operands(e, wire), op->count, e->id, pc);
}

/* One remembered position per site of the function just written. */
static void field_caches(Emitter *e) {
  for (uint32_t i = 0; i < e->field_count; i++) {
    fprintf(e->out, "@field_slot_%u_%u = internal global i32 0, align 4\n", e->id,
            e->field_sites[i]);
  }
  free(e->field_sites);
  e->field_sites = NULL;
  e->field_count = e->field_capacity = 0;
}
