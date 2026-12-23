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
        "define internal ptr @zx_field_slot(ptr %base, ptr %key, ptr %cache) {\n"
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
          "  %%plain = icmp eq ptr %%data, null\n"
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
          FIELD_SLOT_SEARCH);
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

/* Try the remembered field and fall back to the general operation at dyn. */
static void field_access(Emitter *e, uint32_t pc, int read, const uint32_t *a,
                         uint32_t key) {
  FILE *out = e->out;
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
  address(out, pc, "base", a[read ? 1 : 0]);
  address(out, pc, "key", key);
  address(out, pc, "reg", a[read ? 0 : 2]);
  fprintf(out,
          "  %%slot%u = call ptr @zx_field_slot(ptr %%base%u, ptr %%key%u, "
          "ptr @field%u.%u)\n"
          "  %%ok%u = icmp ne ptr %%slot%u, null\n"
          "  br i1 %%ok%u, label %%hit%u, label %%dyn%u\nhit%u:\n"
          "  call void @zx_value_copy(ptr %%%s%u, ptr %%%s%u)\n"
          "  br label %%join%u\ndyn%u:\n",
          pc, pc, pc, e->id, pc, pc, pc, pc, pc, pc, pc, read ? "reg" : "slot", pc,
          read ? "slot" : "reg", pc, pc, pc);
}

/* One remembered position per site of the function just written. */
static void field_caches(Emitter *e) {
  for (uint32_t i = 0; i < e->field_count; i++) {
    fprintf(e->out, "@field%u.%u = internal global i32 0, align 4\n", e->id,
            e->field_sites[i]);
  }
  free(e->field_sites);
  e->field_sites = NULL;
  e->field_count = e->field_capacity = 0;
}
