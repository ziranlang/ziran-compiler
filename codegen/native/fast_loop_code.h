/* The code of a fast loop: a function that the body calls at the loop's head. It
 * answers where the body goes on, or 0 for the head itself. */
typedef struct {
  char s[48];
} FastText;

static FastText fast_text_of(const char *format, ...)
    __attribute__((format(printf, 1, 2)));
static FastText fast_emit(FastLoop *l, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

static FastText fast_text_of(const char *format, ...) {
  FastText text;
  va_list args;
  va_start(args, format);
  vsnprintf(text.s, sizeof text.s, format, args);
  va_end(args);
  return text;
}

/* Write one operation and name its result. */
static FastText fast_emit(FastLoop *l, const char *format, ...) {
  uint32_t n = l->names++;
  va_list args;
  fprintf(l->out, "  %%v%u = ", n);
  va_start(args, format);
  vfprintf(l->out, format, args);
  va_end(args);
  fputc('\n', l->out);
  return fast_text_of("%%v%u", n);
}

/* The kind, length and elements of an array, a typed array or a text, or kind 0.
 * Then the place of a record's own field, by the same rules as @zx_field_slot. */
static void fast_helpers(FILE *out) {
  fprintf(out,
          "define internal {i32, i64, ptr} @zx_array_view(i32 %%tag, i64 %%payload) "
          "alwaysinline {\nentry:\n"
          "  %%h = inttoptr i64 %%payload to ptr\n"
          "  switch i32 %%tag, label %%none [i32 %u, label %%array i32 %u, label "
          "%%text i32 %u, label %%view]\n",
          ZX_ARRAY, ZX_STRING, ZX_USERDATA);
  fprintf(out,
          "array:\n"
          "  %%bp = getelementptr %%Array, ptr %%h, i32 0, i32 2\n"
          "  %%builtin = load i16, ptr %%bp, !tbaa !10\n"
          "  %%plain = icmp eq i16 %%builtin, 0\n"
          "  %%sp = getelementptr %%Array, ptr %%h, i32 0, i32 6\n"
          "  %%side = load ptr, ptr %%sp, !tbaa !10\n"
          "  %%simple = icmp eq ptr %%side, null\n"
          "  %%dense = and i1 %%plain, %%simple\n"
          "  %%ip = getelementptr %%Array, ptr %%h, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip, !tbaa !10\n"
          "  br label %%sized\n"
          "text:\n"
          "  %%tp = getelementptr %%Array, ptr %%h, i32 0, i32 6\n"
          "  %%units = load ptr, ptr %%tp, !tbaa !10\n"
          "  br label %%sized\n"
          "sized:\n"
          "  %%fine = phi i1 [%%dense, %%array], [true, %%text]\n"
          "  %%shape = phi i32 [%d, %%array], [%d, %%text]\n"
          "  %%start = phi ptr [%%items, %%array], [%%units, %%text]\n"
          "  %%lp = getelementptr %%Array, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp, !tbaa !10\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  br label %%limit\n",
          FAST_DENSE, FAST_TEXT);
  fputs("view:\n"
        "  %wp = getelementptr %Array, ptr %h, i32 0, i32 3\n"
        "  %words = load i32, ptr %wp, !tbaa !10\n"
        "  %count = zext i32 %words to i64\n"
        "  %some = icmp ne i32 %words, 0\n"
        "  br i1 %some, label %span, label %none\n"
        "span:\n"
        "  %dp = getelementptr %Array, ptr %h, i32 0, i32 6\n"
        "  %data = load ptr, ptr %dp, !tbaa !10\n"
        "  %flag = getelementptr ptr, ptr %data, i32 1\n"
        "  %address = load ptr, ptr %flag, !tbaa !10\n"
        "  %detached = load i32, ptr %address, !tbaa !10\n"
        "  %attached = icmp eq i32 %detached, 0\n"
        "  %kp = getelementptr ptr, ptr %data, i32 2\n"
        "  %format = load i32, ptr %kp, !tbaa !10\n"
        "  %bytes = load ptr, ptr %data, !tbaa !10\n"
        "  br label %limit\n"
        "limit:\n"
        "  %good = phi i1 [%fine, %sized], [%attached, %span]\n"
        "  %what = phi i32 [%shape, %sized], [%format, %span]\n"
        "  %n = phi i64 [%length, %sized], [%count, %span]\n"
        "  %at = phi ptr [%start, %sized], [%bytes, %span]\n"
        "  %small = icmp ule i64 %n, 2147483647\n"
        "  %both = and i1 %good, %small\n"
        "  %kind = select i1 %both, i32 %what, i32 0\n"
        "  br label %done\n"
        "none:\n  br label %done\n"
        "done:\n"
        "  %k = phi i32 [%kind, %limit], [0, %none]\n"
        "  %l = phi i64 [%n, %limit], [0, %none]\n"
        "  %p = phi ptr [%at, %limit], [null, %none]\n"
        "  %a = insertvalue {i32, i64, ptr} poison, i32 %k, 0\n"
        "  %b = insertvalue {i32, i64, ptr} %a, i64 %l, 1\n"
        "  %c = insertvalue {i32, i64, ptr} %b, ptr %p, 2\n"
        "  ret {i32, i64, ptr} %c\n}\n",
        out);
  fprintf(out,
          "define internal ptr @zx_field_search(ptr %%h, ptr %%name, ptr %%cache) "
          "noinline {\nentry:\n"
          "  %%lp = getelementptr %%Record, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  %%kyp = getelementptr %%Record, ptr %%h, i32 0, i32 8\n"
          "  %%keys = load ptr, ptr %%kyp\n"
          "  %%few = icmp ule i64 %%length, %u\n"
          "  br i1 %%few, label %%scan, label %%miss\n"
          "scan:\n"
          "  %%j = phi i64 [0, %%entry], [%%next, %%step]\n"
          "  %%more = icmp ult i64 %%j, %%length\n"
          "  br i1 %%more, label %%compare, label %%miss\n"
          "compare:\n"
          "  %%jp = getelementptr %%Value, ptr %%keys, i64 %%j, i32 1\n"
          "  %%candidate = load ptr, ptr %%jp\n"
          "  %%found = icmp eq ptr %%candidate, %%name\n"
          "  br i1 %%found, label %%hit, label %%step\n"
          "step:\n  %%next = add i64 %%j, 1\n  br label %%scan\n"
          "hit:\n"
          "  %%position = trunc i64 %%j to i32\n"
          "  store atomic i32 %%position, ptr %%cache monotonic, align 4\n"
          "  %%ip = getelementptr %%Record, ptr %%h, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%slot = getelementptr %%Value, ptr %%items, i64 %%j\n"
          "  ret ptr %%slot\n"
          "miss:\n  ret ptr null\n}\n",
          FIELD_SLOT_SEARCH);
  fprintf(out,
          "define internal ptr @zx_field_place(i32 %%tag, i64 %%payload, ptr %%name, "
          "ptr %%cache) alwaysinline {\nentry:\n"
          "  %%h = inttoptr i64 %%payload to ptr\n"
          "  %%record = icmp eq i32 %%tag, %u\n"
          "  br i1 %%record, label %%shape, label %%miss\n"
          "shape:\n"
          "  %%dp = getelementptr %%Record, ptr %%h, i32 0, i32 6\n"
          "  %%data = load ptr, ptr %%dp, !tbaa !10\n"
          "  %%plain = icmp eq ptr %%data, null\n"
          "  br i1 %%plain, label %%probe, label %%miss\n"
          "probe:\n"
          "  %%lp = getelementptr %%Record, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp, !tbaa !10\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  %%c = load atomic i32, ptr %%cache monotonic, align 4\n"
          "  %%at = zext i32 %%c to i64\n"
          "  %%inside = icmp ult i64 %%at, %%length\n"
          "  br i1 %%inside, label %%check, label %%search\n"
          "check:\n"
          "  %%kyp = getelementptr %%Record, ptr %%h, i32 0, i32 8\n"
          "  %%keys = load ptr, ptr %%kyp, !tbaa !10\n"
          "  %%cp = getelementptr %%Value, ptr %%keys, i64 %%at, i32 1\n"
          "  %%cached = load ptr, ptr %%cp, !tbaa !10\n"
          "  %%same = icmp eq ptr %%cached, %%name\n"
          "  br i1 %%same, label %%hit, label %%search\n"
          "search:\n"
          "  %%found = call ptr @zx_field_search(ptr %%h, ptr %%name, ptr %%cache)\n"
          "  ret ptr %%found\n"
          "hit:\n"
          "  %%ip = getelementptr %%Record, ptr %%h, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip, !tbaa !10\n"
          "  %%slot = getelementptr %%Value, ptr %%items, i64 %%at\n"
          "  ret ptr %%slot\n"
          "miss:\n  ret ptr null\n}\n",
          ZX_OBJECT);
  /* Whether a record has the class and the names of fields that LAST has. */
  fprintf(out,
          "define internal i1 @zx_same_class(i32 %%tag, i64 %%payload, ptr %%last) "
          "alwaysinline {\nentry:\n"
          "  %%h = inttoptr i64 %%payload to ptr\n"
          "  %%record = icmp eq i32 %%tag, %u\n"
          "  %%known = icmp ne ptr %%last, null\n"
          "  %%both = and i1 %%record, %%known\n"
          "  br i1 %%both, label %%head, label %%other\nother:\n  ret i1 false\nhead:\n"
          "  %%again = icmp eq ptr %%h, %%last\n"
          "  br i1 %%again, label %%same, label %%look\nsame:\n  ret i1 true\nlook:\n"
          "  %%dp = getelementptr %%Record, ptr %%h, i32 0, i32 6\n"
          "  %%data = load ptr, ptr %%dp, !tbaa !10\n"
          "  %%plain = icmp eq ptr %%data, null\n"
          "  %%bp = getelementptr %%Record, ptr %%h, i32 0, i32 2\n"
          "  %%kind = load i16, ptr %%bp, !tbaa !10\n"
          "  %%bq = getelementptr %%Record, ptr %%last, i32 0, i32 2\n"
          "  %%kind2 = load i16, ptr %%bq, !tbaa !10\n"
          "  %%class = icmp eq i16 %%kind, %%kind2\n"
          "  %%lp = getelementptr %%Record, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp, !tbaa !10\n"
          "  %%lq = getelementptr %%Record, ptr %%last, i32 0, i32 4\n"
          "  %%size2 = load ptr, ptr %%lq, !tbaa !10\n"
          "  %%long = icmp eq ptr %%size, %%size2\n"
          "  %%a = and i1 %%plain, %%class\n  %%b = and i1 %%a, %%long\n"
          "  br i1 %%b, label %%keys, label %%other\nkeys:\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  %%kp = getelementptr %%Record, ptr %%h, i32 0, i32 8\n"
          "  %%names = load ptr, ptr %%kp, !tbaa !10\n"
          "  %%kq = getelementptr %%Record, ptr %%last, i32 0, i32 8\n"
          "  %%names2 = load ptr, ptr %%kq, !tbaa !10\n"
          "  %%shared = icmp eq ptr %%names, %%names2\n"
          "  br i1 %%shared, label %%same, label %%scan\nscan:\n"
          "  %%j = phi i64 [0, %%keys], [%%next, %%compare]\n"
          "  %%more = icmp ult i64 %%j, %%length\n"
          "  br i1 %%more, label %%compare, label %%same\ncompare:\n"
          "  %%p = getelementptr %%Value, ptr %%names, i64 %%j, i32 1\n"
          "  %%x = load ptr, ptr %%p, !tbaa !10\n"
          "  %%q = getelementptr %%Value, ptr %%names2, i64 %%j, i32 1\n"
          "  %%y = load ptr, ptr %%q, !tbaa !10\n"
          "  %%equal = icmp eq ptr %%x, %%y\n  %%next = add i64 %%j, 1\n"
          "  br i1 %%equal, label %%scan, label %%other\n}\n",
          ZX_OBJECT);
  /* An element of a list or a typed array, or nothing. */
  fprintf(out,
          "define internal {i32, i64} @zx_fast_number(i32 %%kind, ptr %%bytes, i64 "
          "%%wide) noinline {\nentry:\n");
  element_switch(out);
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    element_slot(out, k);
    element_number(out, k);
    fputs("  br label %held\n", out);
  }
  fputs("held:\n  %n = phi double ", out);
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    fprintf(out, "%s[%%n%d, %%kind%d]", k == ZX_TA_I8 ? "" : ", ", k, k);
  }
  fprintf(out,
          "\n  %%bits = bitcast double %%n to i64\n"
          "  %%r = insertvalue {i32, i64} {i32 %u, i64 0}, i64 %%bits, 1\n"
          "  ret {i32, i64} %%r\nmiss:\n  ret {i32, i64} {i32 %u, i64 0}\n}\n",
          ZX_NUMBER, ZX_VOID);
  fprintf(out,
          "define internal {i32, i64} @zx_fast_element(i32 %%kind, ptr %%place, i64 "
          "%%i) alwaysinline {\nentry:\n"
          "  %%dense = icmp eq i32 %%kind, %d\n"
          "  br i1 %%dense, label %%list, label %%other, !prof !8\nlist:\n"
          "  %%slot = getelementptr %%Value, ptr %%place, i64 %%i\n"
          "  %%tag = load i32, ptr %%slot, !tbaa !14\n"
          "  %%at = getelementptr %%Value, ptr %%slot, i64 0, i32 1\n"
          "  %%x = load i64, ptr %%at, !tbaa !14\n"
          "  %%a = insertvalue {i32, i64} poison, i32 %%tag, 0\n"
          "  %%b = insertvalue {i32, i64} %%a, i64 %%x, 1\n"
          "  ret {i32, i64} %%b\nother:\n"
          "  %%c = call {i32, i64} @zx_fast_number(i32 %%kind, ptr %%place, i64 %%i)\n"
          "  ret {i32, i64} %%c\n}\n",
          FAST_DENSE);
  /* Puts a number into a typed array and says whether it could. */
  fprintf(out,
          "define internal i1 @zx_fast_put(i32 %%kind, ptr %%bytes, i64 %%wide, i32 "
          "%%tag, i64 %%payload) noinline {\nentry:\n"
          "  %%v = bitcast i64 %%payload to double\n"
          "  %%numeric = icmp eq i32 %%tag, %u\n"
          "  br i1 %%numeric, label %%write, label %%miss\nwrite:\n",
          ZX_NUMBER);
  element_switch(out);
  element_stores(out);
  fputs("miss:\n  ret i1 false\n}\n", out);
  /* Whether two values are the same, or -1 where only the runner knows. */
  fprintf(out,
          "define internal i32 @zx_fast_same(i32 %%s, i64 %%x, i32 %%t, i64 %%y) "
          "noinline {\nentry:\n"
          "  %%alike = icmp eq i32 %%s, %%t\n"
          "  br i1 %%alike, label %%kind, label %%no\nkind:\n"
          "  switch i32 %%s, label %%unknown [i32 %u, label %%yes i32 %u, label %%yes "
          "i32 %u, label %%number i32 %u, label %%number i32 %u, label %%it i32 %u, "
          "label %%it i32 %u, label %%it i32 %u, label %%text]\nnumber:\n"
          "  %%f = bitcast i64 %%x to double\n  %%g = bitcast i64 %%y to double\n"
          "  %%equal = fcmp oeq double %%f, %%g\n  %%n = zext i1 %%equal to i32\n"
          "  ret i32 %%n\nit:\n  %%one = icmp eq i64 %%x, %%y\n"
          "  %%i = zext i1 %%one to i32\n  ret i32 %%i\ntext:\n"
          "  %%itself = icmp eq i64 %%x, %%y\n"
          "  br i1 %%itself, label %%yes, label %%units\nunits:\n"
          "  %%p = inttoptr i64 %%x to ptr\n  %%q = inttoptr i64 %%y to ptr\n"
          "  %%u = call i32 @zx_same_units(ptr %%p, ptr %%q)\n  ret i32 %%u\n"
          "yes:\n  ret i32 1\nno:\n  ret i32 0\nunknown:\n  ret i32 -1\n}\n",
          ZX_VOID, ZX_NULL, ZX_NUMBER, ZX_BOOLEAN, ZX_ARRAY, ZX_OBJECT, ZX_FUNCTION,
          ZX_STRING);
  /* WHAT the ZX_SHAPE says, a record or an array, from the free memory that the runner
     has laid out, when shape SLOT knows how. The caller writes its values. */
  _Static_assert(sizeof(ZxRun) == 4 * sizeof(void *) &&
                     offsetof(ZxShape, what) == 3 * sizeof(void *) &&
                     offsetof(ZxHeap, mark) == offsetof(ZxHeap, keys) + sizeof(void *),
                 "update the LLVM code that makes records");
  fprintf(out,
          "%%Slot = type {double}\n"
          "%%Fixed = type {ptr, i16, i16, i32, ptr, ptr, ptr, ptr, ptr, ptr, "
          "[0 x %%Value]}\n"
          "define internal ptr @zx_fast_made(ptr %%ctx, i32 %%what, ptr %%names, "
          "i32 %%slot) noinline {\nentry:\n"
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
          "  br i1 %%room, label %%make, label %%slow, !prof !8\nmake:\n"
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
          "  %%list = icmp eq i16 %%kind, %d\n"
          "  %%type = select i1 %%list, i16 %u, i16 %u\n"
          "  store i16 %%type, ptr %%h1\n"
          "  %%builtin = select i1 %%list, i16 0, i16 %%kind\n"
          "  %%h2 = getelementptr %%Fixed, ptr %%h, i32 0, i32 2\n"
          "  store i16 %%builtin, ptr %%h2\n"
          "  %%h3 = getelementptr %%Fixed, ptr %%h, i32 0, i32 3\n"
          "  store i32 0, ptr %%h3\n"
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
          "  %%array = icmp eq i16 %%kind, %d\n"
          "  br i1 %%array, label %%slow.list, label %%slow.record\nslow.list:\n"
          "  %%all = call ptr @zx_ir_list(ptr %%ctx, i32 %%count, i32 %%slot)\n"
          "  ret ptr %%all\nslow.record:\n"
          "  %%class = zext i16 %%kind to i32\n"
          "  %%new = call ptr @zx_ir_record(ptr %%ctx, i32 %%class, ptr %%names, "
          "i32 %%count, i32 %%slot)\n"
          "  ret ptr %%new\n}\n",
          ZX_LIST_KIND, ZX_ARRAY, ZX_OBJECT, ZX_LIST_KIND);
  /* Compares two texts as the operation OP of ARITH does, or -1 for other values. */
  fputs("define internal i32 @zx_fast_texts(i32 %s, i64 %x, i32 %t, i64 %y, i32 %op) "
        "noinline {\nentry:\n"
        "  %a = alloca %Value\n  %b = alloca %Value\n  %d = alloca %Value\n"
        "  store i32 %s, ptr %a\n"
        "  %ap = getelementptr %Value, ptr %a, i32 0, i32 1\n  store i64 %x, ptr %ap\n"
        "  store i32 %t, ptr %b\n"
        "  %bp = getelementptr %Value, ptr %b, i32 0, i32 1\n  store i64 %y, ptr %bp\n"
        "  %done = call i1 @zx_texts_compare(ptr %a, ptr %b, ptr %d, i32 %op)\n"
        "  br i1 %done, label %yes, label %no\nno:\n  ret i32 -1\nyes:\n"
        "  %dp = getelementptr %Value, ptr %d, i32 0, i32 1\n"
        "  %n = load double, ptr %dp\n  %r = fptoui double %n to i32\n"
        "  ret i32 %r\n}\n"
        "define internal ptr @zx_fast_variable(ptr %ctx, ptr %ops) alwaysinline {\n"
        "  %m = call i32 @zx_index(ptr %ops, i32 0)\n"
        "  %i = call i32 @zx_index(ptr %ops, i32 1)\n"
        "  %p = getelementptr %Context, ptr %ctx, i32 0, i32 2\n"
        "  %modules = load ptr, ptr %p\n"
        "  %g = getelementptr %Module, ptr %modules, i32 %m, i32 5\n"
        "  %slots = load ptr, ptr %g\n"
        "  %s = getelementptr %Value, ptr %slots, i32 %i\n  ret ptr %s\n}\n",
        out);
  /* The items of an array for an operation of ZX_LIST, with room for one more, or
     null. The runner has said that the operation is what it seems when its bit is
     set. */
  fprintf(out,
          "define internal ptr @zx_fast_room(ptr %%ctx, i32 %%tag, i64 %%payload, ptr "
          "%%name, i32 %%bit) alwaysinline {\nentry:\n"
          "  %%list = icmp eq i32 %%tag, %u\n"
          "  br i1 %%list, label %%array, label %%none\narray:\n"
          "  %%h = inttoptr i64 %%payload to ptr\n"
          "  %%bp = getelementptr %%Array, ptr %%h, i32 0, i32 2\n"
          "  %%builtin = load i16, ptr %%bp, !tbaa !10\n"
          "  %%plain = icmp eq i16 %%builtin, 0\n"
          "  %%sp = getelementptr %%Array, ptr %%h, i32 0, i32 6\n"
          "  %%side = load ptr, ptr %%sp, !tbaa !10\n"
          "  %%simple = icmp eq ptr %%side, null\n"
          "  %%pp = getelementptr %%Record, ptr %%h, i32 0, i32 8\n"
          "  %%parent = load ptr, ptr %%pp, !tbaa !10\n"
          "  %%usual = icmp eq ptr %%parent, null\n",
          ZX_ARRAY);
  fprintf(out,
          "  %%tp = getelementptr %%Context, ptr %%ctx, i32 0, i32 3\n"
          "  %%texts = load ptr, ptr %%tp\n"
          "  %%methods = load i32, ptr %%texts\n"
          "  %%both = and i32 %%methods, %%bit\n"
          "  %%known = icmp ne i32 %%both, 0\n"
          "  %%lp = getelementptr %%Array, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp, !tbaa !10\n"
          "  %%cp = getelementptr %%Array, ptr %%h, i32 0, i32 5\n"
          "  %%capacity = load ptr, ptr %%cp, !tbaa !10\n"
          "  %%space = icmp ult ptr %%size, %%capacity\n"
          "  %%shrinks = icmp eq i32 %%bit, %u\n"
          "  %%room = or i1 %%space, %%shrinks\n"
          "  %%a = and i1 %%plain, %%simple\n  %%b = and i1 %%usual, %%known\n"
          "  %%c = and i1 %%a, %%room\n  %%d = and i1 %%b, %%c\n"
          "  br i1 %%d, label %%ready, label %%ask, !prof !8\nready:\n"
          "  %%ip = getelementptr %%Array, ptr %%h, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip, !tbaa !10\n  ret ptr %%items\nask:\n"
          "  %%asked = call ptr @zx_ir_room(ptr %%ctx, ptr %%h, ptr %%name, i32 "
          "%%bit)\n"
          "  ret ptr %%asked\nnone:\n  ret ptr null\n}\n",
          ZX_LIST_POP);
  fprintf(out,
          "define internal void @zx_fast_wait(ptr %%state) noinline cold {\n"
          "  %%p = getelementptr i32, ptr %%state, i32 1\n"
          "  %%last = load atomic i32, ptr %%p monotonic, align 4\n"
          "  %%twice = shl i32 %%last, 1\n"
          "  %%more = or i32 %%twice, 1\n"
          "  %%next = and i32 %%more, %d\n"
          "  store atomic i32 %%next, ptr %%p monotonic, align 4\n"
          "  store atomic i32 %%next, ptr %%state monotonic, align 4\n"
          "  ret void\n}\n",
          FAST_WAIT);
  for (int bits = 32; bits <= 64; bits += 32) {
    for (int i = 0; i < 3; i++) {
      static const char *const name[] = {"add", "sub", "mul"};
      fprintf(out, "declare {i%d, i1} @llvm.s%s.with.overflow.i%d(i%d, i%d)\n", bits,
              name[i], bits, bits, bits);
    }
  }
  fputs("declare i32 @llvm.fptosi.sat.i32.f64(double)\n"
        "declare double @llvm.copysign.f64(double, double)\n"
        "declare i64 @llvm.smax.i64(i64, i64)\ndeclare i64 @llvm.smin.i64(i64, i64)\n",
        out);
}

static uint32_t fast_number(const FastLoop *l, const FastWeb *w) {
  return (uint32_t)(w - l->webs);
}

static int fast_bit(const FastLoop *l, const uint64_t *set, uint32_t r) {
  return r < l->f->registers && copy_live(set, r);
}

/* Put the registers in SET back where the body and the collector find them. */
static void fast_store(FastLoop *l, const uint32_t *now, const uint64_t *set) {
  FILE *out = l->out;
  uint32_t frame = l->f->registers - l->code->homes;
  for (uint32_t r = 0; r < l->f->registers; r++) {
    if (!fast_bit(l, set, r) || !fast_web(l, now[r])->set) {
      continue;
    }
    const FastWeb *w = fast_web(l, now[r]);
    uint32_t n = l->names++, web = fast_number(l, w);
    fprintf(out, "  %%d%u = getelementptr %%Value, ptr %%%s, i32 %u\n", n,
            r < frame ? "regs" : "homes", r < frame ? r : r - frame);
    fprintf(out, "  %%p%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n", n, n);
    if (w->cls == FAST_VALUE) {
      fprintf(out,
              "  %%t%u = load i32, ptr %%w%u\n  store i32 %%t%u, ptr %%d%u\n"
              "  %%x%u = load i64, ptr %%x.w%u\n  store i64 %%x%u, ptr %%p%u\n",
              n, web, n, n, n, web, n, n);
      continue;
    }
    static const char *const type[] = {NULL, "i1", "double", "i32", "i32", "i64"};
    fprintf(out, "  %%x%u = load %s, ptr %%w%u\n", n, type[w->cls], web);
    if (w->cls != FAST_NUMBER) {
      fprintf(out, "  %%f%u = %sitofp %s %%x%u to double\n", n,
              w->cls >= FAST_INT ? "s" : "u", type[w->cls], n);
    }
    fprintf(out, "  store i32 %u, ptr %%d%u\n  store double %%%c%u, ptr %%p%u\n",
            w->cls == FAST_BOOL ? ZX_BOOLEAN : ZX_NUMBER, n,
            w->cls == FAST_NUMBER ? 'x' : 'f', n, n);
    /* As release_frame() does where the body itself sets the number. */
    if (r >= frame && l->code->heap[l->code->slots[r - frame]]) {
      fprintf(out,
              "  %%free%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
              "  store %%Value zeroinitializer, ptr %%free%u\n",
              n, l->code->slots[r - frame], n);
    }
  }
  for (uint32_t i = 0; i < l->field_count; i++) {
    if (l->kept[i] == 2) {
      uint32_t n = l->names++;
      fprintf(out,
              "  %%k%u = load double, ptr %%kept%u\n  %%f%u = load ptr, ptr %%field%u\n"
              "  %%p%u = getelementptr %%Value, ptr %%f%u, i64 0, i32 1\n"
              "  store double %%k%u, ptr %%p%u, !tbaa !14\n",
              n, i, n, i, n, n, n, n);
    }
  }
  if (l->lines) {
    uint32_t n = l->names++;
    fprintf(out,
            "  %%l%u = load ptr, ptr %%line\n  %%o%u = icmp eq ptr %%l%u, null\n"
            "  br i1 %%o%u, label %%g%u, label %%h%u\nh%u:\n"
            "  call void @zx_set_line(ptr %%ctx, ptr %%l%u)\n  br label %%g%u\ng%u:\n",
            n, n, n, n, n, n, n, n, n, n);
  }
}

/* Where the body can take over instead of at PC: a load of a constant key may
 * belong to the operation after it. */
static uint32_t fast_resume(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  if (pc == l->head || (op->op != ZX_OP_GET && op->op != ZX_OP_SET)) {
    return pc;
  }
  uint32_t key = op->args[op->op == ZX_OP_GET ? 2 : 1], from = pc;
  const unsigned char *label = l->flow->label;
  if (!label[from] && op[-1].op == ZX_OP_MOVE && op[-1].args[0] != key &&
      op[-1].args[1] != key) {
    from--;
  }
  return !label[from] && l->f->code[from - 1].op == ZX_OP_STRING &&
                 l->f->code[from - 1].args[0] == key
             ? from - 1
             : pc;
}

/* The way out at the operation being written. The body starts again where its last run
 * of operations without effect began. */
static FastText fast_leave(FastLoop *l) {
  if (l->pc == FAST_NONE || l->leaf) {
    return fast_text_of("%%refuse");
  }
  if (l->safe == FAST_NONE) {
    l->safe = l->pc;
    memcpy(l->held, l->now, l->registers * sizeof *l->held);
  }
  uint32_t *leave = l->leave + l->safe - l->head;
  if (!*leave) {
    *leave = 1;
    FILE *out = l->out;
    l->out = l->leaves;
    uint32_t at = fast_resume(l, l->safe), n = 0;
    fprintf(l->out, "leave%u:\n", l->safe);
    fast_store(l, l->held, l->live + (size_t)(at - l->head) * l->flow->width);
    if (at != l->head) {
      while (n < l->resumes && l->resume[n] != at) {
        n++;
      }
      if (n == l->resumes) {
        l->resume[l->resumes++] = at;
      }
      n++;
    }
    fprintf(l->out, "  call void @zx_fast_wait(ptr @fast_wait_%u_%u)\n  ret i32 %u\n",
            l->e->id, l->head, n);
    l->out = out;
  }
  return fast_text_of("%%leave%u", l->safe);
}

/* Whether the body can't start again at SAFE once the operation at PC has run: others
 * could tell, or it changed a variable that the body reads from there. */
static int fast_settles(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  if (op->op == ZX_OP_SET ||
      (fast_calls(op) && (fast_list_method(l, pc) || fast_call_writes(l, pc)))) {
    return 1;
  }
  if (l->safe == FAST_NONE || !op->count || !(copy_operand(op, 0) & OPERAND_WRITES) ||
      (op->op == ZX_OP_MOVE && op->args[0] == op->args[1])) {
    return 0;
  }
  const uint64_t *live =
      l->live + (size_t)(fast_resume(l, l->safe) - l->head) * l->flow->width;
  const FastWeb *d = fast_at(l, pc, 0);
  for (uint32_t r = 0; r < l->f->registers; r++) {
    if (fast_bit(l, live, r) && fast_web(l, l->held[r]) == d) {
      return 1;
    }
  }
  return 0;
}

static void fast_check(FastLoop *l, FastText condition) {
  uint32_t n = l->names++;
  fprintf(l->out, "  br i1 %s, label %%ok%u, label %s, !prof !8\nok%u:\n", condition.s,
          n, fast_leave(l).s, n);
}

static FastText fast_load(FastLoop *l, const FastWeb *w, const char *type) {
  return fast_emit(l, "load %s, ptr %%w%u", type, fast_number(l, w));
}

/* The number in a value that is checked only here. */
static FastText fast_late(FastLoop *l, const FastWeb *w) {
  FastText tag = fast_load(l, w, "i32");
  fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", tag.s, ZX_NUMBER));
  return fast_emit(l, "load double, ptr %%x.w%u", fast_number(l, w));
}

static FastText fast_whole_of(FastLoop *l, FastText x, int sign);

static FastText fast_literal(double value) {
  uint64_t bits;
  memcpy(&bits, &value, sizeof bits);
  return fast_text_of("0x%016" PRIX64, bits);
}

/* An operand as an integer of 64 bits. */
static FastText fast_int(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_at(l, pc, k);
  double c;
  if (fast_constant(l, pc, k, &c)) {
    return fast_text_of("%" PRId64, (int64_t)c);
  }
  if (w->cls == FAST_WIDE) {
    return fast_load(l, w, "i64");
  }
  FastText x = fast_load(l, w, "i32");
  return fast_emit(l, "sext i32 %s to i64", x.s);
}

static FastText fast_double(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_at(l, pc, k);
  double c;
  if (fast_constant(l, pc, k, &c)) {
    return fast_literal(c);
  }
  if (w->cls == FAST_NUMBER) {
    return fast_load(l, w, "double");
  }
  if (w->cls == FAST_VALUE) {
    return fast_late(l, w);
  }
  const char *type = w->cls == FAST_WIDE ? "i64" : "i32";
  FastText x = fast_load(l, w, type);
  return fast_emit(l, "%citofp %s %s to double", w->cls == FAST_WORD ? 'u' : 's', type,
                   x.s);
}

/* An operand modulo 2^32. */
static FastText fast_word(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_at(l, pc, k);
  double c;
  uint32_t word;
  uint64_t bits;
  if (fast_constant(l, pc, k, &c)) {
    memcpy(&bits, &c, sizeof bits);
    if (const_word(bits, &word)) {
      return fast_text_of("%" PRId64, zx_i32_signed(word));
    }
  }
  if (w->cls == FAST_NUMBER || w->cls == FAST_VALUE) {
    FastText x = fast_double(l, pc, k);
    return fast_emit(l, "call i32 @zx_ir_word(double %s)", x.s);
  }
  if (w->cls == FAST_WIDE) {
    FastText x = fast_load(l, w, "i64");
    return fast_emit(l, "trunc i64 %s to i32", x.s);
  }
  return fast_load(l, w, "i32");
}

typedef struct {
  FastText tag, payload;
} FastPair;

static FastPair fast_pair(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_at(l, pc, k);
  FastPair pair;
  if (w->cls == FAST_VALUE) {
    pair.tag = fast_load(l, w, "i32");
    pair.payload = fast_emit(l, "load i64, ptr %%x.w%u", fast_number(l, w));
    return pair;
  }
  pair.tag = fast_text_of("%u", w->cls == FAST_BOOL ? ZX_BOOLEAN : ZX_NUMBER);
  if (w->cls == FAST_BOOL) {
    FastText x = fast_load(l, w, "i1");
    pair.payload = fast_emit(l, "select i1 %s, i64 4607182418800017408, i64 0", x.s);
  } else {
    FastText x = fast_double(l, pc, k);
    pair.payload = fast_emit(l, "bitcast double %s to i64", x.s);
  }
  return pair;
}

/* Whether an operand counts as true. */
static FastText fast_truth(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_at(l, pc, k);
  if (w->cls == FAST_BOOL) {
    return fast_load(l, w, "i1");
  }
  if (w->cls == FAST_NUMBER) {
    FastText x = fast_load(l, w, "double");
    return fast_emit(l, "fcmp one double %s, 0.0", x.s);
  }
  if (w->cls != FAST_VALUE) {
    const char *type = w->cls == FAST_WIDE ? "i64" : "i32";
    FastText x = fast_load(l, w, type);
    return fast_emit(l, "icmp ne %s %s, 0", type, x.s);
  }
  FastPair v = fast_pair(l, pc, k);
  uint32_t n = l->names++;
  fprintf(l->out,
          "  switch i32 %s, label %s [i32 %u, label %%true%u i32 %u, label %%true%u "
          "i32 %u, label %%true%u i32 %u, label %%false%u i32 %u, label %%false%u "
          "i32 %u, label %%number%u i32 %u, label %%number%u]\n"
          "true%u:\n  br label %%truth%u\nfalse%u:\n  br label %%truth%u\n"
          "number%u:\n  %%x%u = bitcast i64 %s to double\n"
          "  %%y%u = fcmp one double %%x%u, 0.0\n  br label %%truth%u\ntruth%u:\n",
          v.tag.s, fast_leave(l).s, ZX_ARRAY, n, ZX_OBJECT, n, ZX_FUNCTION, n, ZX_VOID,
          n, ZX_NULL, n, ZX_NUMBER, n, ZX_BOOLEAN, n, n, n, n, n, n, n, v.payload.s, n,
          n, n, n);
  return fast_emit(l,
                   "phi i1 [true, %%true%u], [false, %%false%u], [%%y%u, %%number%u]",
                   n, n, n, n);
}

static FastPair fast_value(FastLoop *l, const FastWeb *w) {
  FastPair v;
  v.tag = fast_load(l, w, "i32");
  v.payload = fast_emit(l, "load i64, ptr %%x.w%u", fast_number(l, w));
  return v;
}

/* Call a helper on the way into the loop, and in a loop that only looks things up. */
static const char *fast_apart(const FastLoop *l) {
  return !l->leaf && (l->brief || l->pc == FAST_NONE) ? " noinline" : "";
}

/* The kind, length and place of the elements that a value has. */
static void fast_view(FastLoop *l, const FastWeb *w) {
  FastPair v = fast_value(l, w);
  FastText view = fast_emit(l, "call {i32, i64, ptr} @zx_array_view(i32 %s, i64 %s)%s",
                            v.tag.s, v.payload.s, fast_apart(l));
  static const char *const part[] = {"kind", "length", "place"};
  static const char *const type[] = {"i32", "i64", "ptr"};
  for (int i = 0; i < 3; i++) {
    FastText x = fast_emit(l, "extractvalue {i32, i64, ptr} %s, %d", view.s, i);
    if (i == 1) {
      x = fast_emit(l, "and i64 %s, %d", x.s, INT32_MAX); /* It is no more than that. */
    }
    fprintf(l->out, "  store %s %s, ptr %%%s%u\n", type[i], x.s, part[i],
            fast_number(l, w));
  }
}

/* The place of field N, or the function that method N runs. Null when there is
 * none, or only the runner can tell. */
static FastText fast_place(FastLoop *l, uint32_t n) {
  FastPair v = fast_value(l, l->webs + l->fields[n]);
  FastText key =
      fast_emit(l, "load ptr, ptr %%key%u", (l->names_of[n] & ~FAST_METHOD) - 1);
  if (l->names_of[n] & FAST_METHOD) {
    return fast_emit(l, "call ptr @zx_ir_method(ptr %%ctx, i32 %s, i64 %s, ptr %s)",
                     v.tag.s, v.payload.s, key.s);
  }
  return fast_emit(l,
                   "call ptr @zx_field_place(i32 %s, i64 %s, ptr %s, ptr "
                   "@%s_field_%u_%u_%u)%s",
                   v.tag.s, v.payload.s, key.s, l->leaf ? "leaf" : "fast", l->e->id,
                   l->head, n, fast_apart(l));
}

/* What the loop keeps at hand of an array, a text or a record. A leaf looks when
 * it needs something, because it may not. */
static void fast_look(FastLoop *l, const FastWeb *w) {
  if (w->cls != FAST_VALUE || l->leaf) {
    return;
  }
  if (w->wants & WANTS_VIEW) {
    fast_view(l, w);
  }
  for (uint32_t n = 0; n < l->field_count; n++) {
    if (l->webs + l->fields[n] != w) {
      continue;
    }
    uint32_t m = l->names++;
    if (l->names_of[n] & FAST_METHOD) {
      /* A record like the last one has the same method. That one is still there,
         because nothing collects before the loop ends. */
      FastPair v = fast_value(l, w);
      FastText last = fast_emit(l, "load ptr, ptr %%like%u", n);
      FastText same = fast_emit(l, "call i1 @zx_same_class(i32 %s, i64 %s, ptr %s)",
                                v.tag.s, v.payload.s, last.s);
      fprintf(l->out, "  br i1 %s, label %%like%u.%u, label %%new%u\nnew%u:\n", same.s,
              n, m, m, m);
      FastText body = fast_place(l, n);
      FastText record = fast_emit(l, "inttoptr i64 %s to ptr", v.payload.s);
      FastText some = fast_emit(l, "icmp ne ptr %s, null", body.s);
      record = fast_emit(l, "select i1 %s, ptr %s, ptr null", some.s, record.s);
      fprintf(l->out,
              "  store ptr %s, ptr %%field%u\n  store ptr %s, ptr %%like%u\n"
              "  br label %%like%u.%u\nlike%u.%u:\n",
              body.s, n, record.s, n, n, m, n, m);
      continue;
    }
    fprintf(l->out, "  store ptr %s, ptr %%field%u\n", fast_place(l, n).s, n);
  }
}

static void fast_look_copy(FastLoop *l, const FastWeb *d, const FastWeb *s) {
  FILE *out = l->out;
  if (l->leaf) {
    return;
  }
  if (d->wants & WANTS_VIEW) {
    static const char *const part[] = {"kind", "length", "place"};
    static const char *const type[] = {"i32", "i64", "ptr"};
    for (int i = 0; i < 3; i++) {
      FastText x =
          fast_emit(l, "load %s, ptr %%%s%u", type[i], part[i], fast_number(l, s));
      fprintf(out, "  store %s %s, ptr %%%s%u\n", type[i], x.s, part[i],
              fast_number(l, d));
    }
  }
  for (uint32_t n = 0; n < l->field_count; n++) {
    if (l->webs + l->fields[n] == d) {
      FastText x =
          fast_emit(l, "load ptr, ptr %%field%u", fast_field(l, s, l->names_of[n], 0));
      fprintf(out, "  store ptr %s, ptr %%field%u\n", x.s, n);
      if (l->names_of[n] & FAST_METHOD) {
        x = fast_emit(l, "load ptr, ptr %%like%u", fast_field(l, s, l->names_of[n], 0));
        fprintf(out, "  store ptr %s, ptr %%like%u\n", x.s, n);
      }
    }
  }
}

/* The integer of 32 bits that a double is. */
static FastText fast_whole_of(FastLoop *l, FastText x, int sign) {
  /* No integer equals a number that has none, so it doesn't matter which one freeze
     makes up for it. */
  FastText i = fast_emit(l, "fptosi double %s to i32", x.s);
  i = fast_emit(l, "freeze i32 %s", i.s);
  FastText back = fast_emit(l, "sitofp i32 %s to double", i.s);
  if (sign) {
    FastText a = fast_emit(l, "bitcast double %s to i64", back.s);
    FastText b = fast_emit(l, "bitcast double %s to i64", x.s);
    fast_check(l, fast_emit(l, "icmp eq i64 %s, %s", a.s, b.s));
  } else {
    fast_check(l, fast_emit(l, "fcmp oeq double %s, %s", back.s, x.s));
  }
  return i;
}

static void fast_set_double(FastLoop *l, const FastWeb *d, FastText x) {
  uint32_t web = fast_number(l, d);
  if (fast_whole_class(d)) {
    FastText i = fast_whole_of(l, x, d->wants & WANTS_SIGN);
    if (d->cls == FAST_WIDE) {
      i = fast_emit(l, "sext i32 %s to i64", i.s);
    }
    fprintf(l->out, "  store %s %s, ptr %%w%u\n", d->cls == FAST_WIDE ? "i64" : "i32",
            i.s, web);
  } else if (d->cls == FAST_NUMBER) {
    fprintf(l->out, "  store double %s, ptr %%w%u\n", x.s, web);
  } else {
    fprintf(l->out, "  store i32 %u, ptr %%w%u\n  store double %s, ptr %%x.w%u\n",
            ZX_NUMBER, web, x.s, web);
  }
}

/* Store an integer that lies between LOW and HIGH. */
static void fast_set_int(FastLoop *l, const FastWeb *d, FastText x, double low,
                         double high) {
  uint32_t web = fast_number(l, d);
  if (d->cls == FAST_WIDE) {
    fprintf(l->out, "  store i64 %s, ptr %%w%u\n", x.s, web);
  } else if (d->cls == FAST_INT) {
    FastText i = fast_emit(l, "trunc i64 %s to i32", x.s);
    if (low < INT32_MIN || high > INT32_MAX) {
      FastText back = fast_emit(l, "sext i32 %s to i64", i.s);
      fast_check(l, fast_emit(l, "icmp eq i64 %s, %s", back.s, x.s));
    }
    fprintf(l->out, "  store i32 %s, ptr %%w%u\n", i.s, web);
  } else {
    fast_set_double(l, d, fast_emit(l, "sitofp i64 %s to double", x.s));
  }
}

static void fast_set_word(FastLoop *l, const FastWeb *d, FastText x) {
  if (d->cls == FAST_WORD) {
    fprintf(l->out, "  store i32 %s, ptr %%w%u\n", x.s, fast_number(l, d));
  } else {
    fast_set_double(l, d, fast_emit(l, "uitofp i32 %s to double", x.s));
  }
}

static void fast_set_bool(FastLoop *l, const FastWeb *d, FastText x) {
  uint32_t web = fast_number(l, d);
  if (d->cls == FAST_BOOL) {
    fprintf(l->out, "  store i1 %s, ptr %%w%u\n", x.s, web);
  } else {
    FastText n = fast_emit(l, "uitofp i1 %s to double", x.s);
    fprintf(l->out, "  store i32 %u, ptr %%w%u\n  store double %s, ptr %%x.w%u\n",
            ZX_BOOLEAN, web, n.s, web);
  }
}

static void fast_set_pair(FastLoop *l, const FastWeb *d, FastPair v) {
  uint32_t web = fast_number(l, d);
  if (d->cls == FAST_VALUE) {
    fprintf(l->out, "  store i32 %s, ptr %%w%u\n  store i64 %s, ptr %%x.w%u\n", v.tag.s,
            web, v.payload.s, web);
    return;
  }
  fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s,
                          d->cls == FAST_BOOL ? ZX_BOOLEAN : ZX_NUMBER));
  FastText x = fast_emit(l, "bitcast i64 %s to double", v.payload.s);
  if (d->cls == FAST_BOOL) {
    fast_set_bool(l, d, fast_emit(l, "fcmp une double %s, 0.0", x.s));
  } else if (d->cls == FAST_WORD) {
    fast_set_word(l, d, fast_emit(l, "call i32 @zx_ir_word(double %s)", x.s));
  } else {
    fast_set_double(l, d, x);
  }
}

static void fast_copy(FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *d = fast_at(l, pc, 0), *s = fast_at(l, pc, k);
  if (s->cls == FAST_BOOL) {
    fast_set_bool(l, d, fast_load(l, s, "i1"));
  } else if (s->cls == FAST_VALUE) {
    fast_set_pair(l, d, fast_pair(l, pc, k));
  } else if (d->cls == FAST_WORD) {
    fast_set_word(l, d, fast_word(l, pc, k));
  } else if (fast_whole_class(d)) {
    fast_set_int(l, d, fast_int(l, pc, k), s->low, s->high);
  } else {
    fast_set_double(l, d, fast_double(l, pc, k));
  }
}

/* The place of an array's element inside its bounds. */
static FastText fast_index(FastLoop *l, uint32_t pc, uint32_t k, uint32_t web) {
  const FastWeb *key = fast_at(l, pc, k);
  FastText i;
  if (fast_whole_class(key)) {
    i = fast_int(l, pc, k);
  } else {
    i = fast_whole_of(l, fast_double(l, pc, k), 0);
    i = fast_emit(l, "sext i32 %s to i64", i.s);
  }
  FastText n = fast_emit(l, "load i64, ptr %%length%u", web);
  fast_check(l, fast_emit(l, "icmp ult i64 %s, %s", i.s, n.s));
  return i;
}

/* Go to the block of the kind that the array has, or of ONLY if that is known. */
static uint32_t fast_kinds(FastLoop *l, uint32_t web, FastText *place, int only) {
  FastText kind = fast_emit(l, "load i32, ptr %%kind%u", web);
  *place = fast_emit(l, "load ptr, ptr %%place%u", web);
  uint32_t n = l->names++;
  if (only) {
    fprintf(l->out, "  br label %%k%d.%u\n", only, n);
    return n;
  }
  fprintf(l->out, "  switch i32 %s, label %s [", kind.s, fast_leave(l).s);
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    fprintf(l->out, "i32 %d, label %%k%d.%u ", k, k, n);
  }
  fprintf(l->out, "i32 %d, label %%k%d.%u]\n", FAST_DENSE, FAST_DENSE, n);
  return n;
}

static void fast_get(FastLoop *l, uint32_t pc) {
  FILE *out = l->out;
  const FastWeb *d = fast_at(l, pc, 0);
  uint32_t web = fast_number(l, fast_at(l, pc, 1));
  if (l->leaf) {
    fast_view(l, l->webs + web);
  }
  FastText i = fast_index(l, pc, 2, web), place;
  int only = fast_steady(l, pc) ? l->kind : 0;
  if (d->cls == FAST_VALUE && (!only || only == FAST_DENSE)) {
    /* Most likely from a list. The others hold numbers only. */
    FastText kind = fast_emit(l, "load i32, ptr %%kind%u", web);
    place = fast_emit(l, "load ptr, ptr %%place%u", web);
    FastText read =
        fast_emit(l, "call {i32, i64} @zx_fast_element(i32 %s, ptr %s, i64 %s)", kind.s,
                  place.s, i.s);
    FastPair v;
    v.tag = fast_emit(l, "extractvalue {i32, i64} %s, 0", read.s);
    v.payload = fast_emit(l, "extractvalue {i32, i64} %s, 1", read.s);
    fast_check(l, fast_emit(l, "icmp ne i32 %s, %u", v.tag.s, ZX_VOID));
    fast_set_pair(l, d, v);
    return;
  }
  uint32_t n = fast_kinds(l, web, &place, only);
  int whole = d->cls == FAST_INT;
  FastText value[ZX_TA_F64 + 1], x;
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    if (only && only != k) {
      continue;
    }
    const char *type = element_type(k);
    int real = k >= ZX_TA_F32, sign = k == ZX_TA_I8 || k == ZX_TA_I16 || k == ZX_TA_I32;
    fprintf(out, "k%d.%u:\n", k, n);
    FastText slot =
        fast_emit(l, "getelementptr %s, ptr %s, i64 %s", type, place.s, i.s);
    x = fast_emit(l, "load %s, ptr %s, align 1, !tbaa !12", type, slot.s);
    if (whole && real) {
      x = k == ZX_TA_F32 ? fast_emit(l, "fpext float %s to double", x.s) : x;
      x = fast_whole_of(l, x, d->wants & WANTS_SIGN);
    } else if (whole) {
      if (k < ZX_TA_I32) {
        x = fast_emit(l, "%cext %s %s to i32", sign ? 's' : 'z', type, x.s);
      }
      if (k == ZX_TA_U32) {
        fast_check(l, fast_emit(l, "icmp sge i32 %s, 0", x.s));
      }
    } else if (k != ZX_TA_F64) {
      x = fast_emit(l, "%s %s %s to double",
                    real   ? "fpext"
                    : sign ? "sitofp"
                           : "uitofp",
                    type, x.s);
    }
    value[k] = x;
    fprintf(out, "  br label %%e%d.%u\ne%d.%u:\n  br label %%join%u\n", k, n, k, n, n);
  }
  x = fast_text_of("undef");
  if (!only || only == FAST_DENSE) {
    fprintf(out, "k%d.%u:\n", FAST_DENSE, n);
    FastText slot = fast_emit(l, "getelementptr %%Value, ptr %s, i64 %s", place.s, i.s);
    FastText tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
    FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
    fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", tag.s, ZX_NUMBER));
    x = fast_emit(l, "load double, ptr %s, !tbaa !14", at.s);
    x = whole ? fast_whole_of(l, x, d->wants & WANTS_SIGN) : x;
    fprintf(out, "  br label %%e%d.%u\ne%d.%u:\n  br label %%join%u\n", FAST_DENSE, n,
            FAST_DENSE, n, n);
  }
  fprintf(out, "join%u:\n", n);
  const char *between = "";
  fprintf(out, "  %%f%u = phi %s ", n, whole ? "i32" : "double");
  for (int k = ZX_TA_I8; k <= (int)FAST_DENSE;
       k = k == ZX_TA_F64 ? (int)FAST_DENSE : k + 1) {
    if (!only || only == k) {
      fprintf(out, "%s[%s, %%e%d.%u]", between, k == FAST_DENSE ? x.s : value[k].s, k,
              n);
      between = ", ";
    }
  }
  fputc('\n', out);
  if (whole) {
    fprintf(out, "  store i32 %%f%u, ptr %%w%u\n", n, fast_number(l, d));
  } else {
    fast_set_double(l, d, fast_text_of("%%f%u", n));
  }
}

/* A leaf that has to give up puts back what it wrote. */
static void fast_remember(FastLoop *l, uint32_t undo, FastText slot, int kind) {
  FILE *out = l->out;
  if (!l->leaf) {
    return;
  }
  int bits = 128;
  if (kind == FAST_DENSE) {
    FastText tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
    FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
    FastText old = fast_emit(l, "load i64, ptr %s, !tbaa !14", at.s);
    fprintf(out, "  store i32 %s, ptr %%undo.tag%u\n  store i64 %s, ptr %%undo.old%u\n",
            tag.s, undo, old.s, undo);
  } else {
    const char *type = element_type(kind);
    bits = kind == ZX_TA_F64 ? 64 : kind == ZX_TA_F32 ? 32 : atoi(type + 1);
    FastText old = fast_emit(l, "load i%d, ptr %s, align 1, !tbaa !12", bits, slot.s);
    if (bits < 64) {
      old = fast_emit(l, "zext i%d %s to i64", bits, old.s);
    }
    fprintf(out, "  store i64 %s, ptr %%undo.old%u\n", old.s, undo);
    l->undo_sizes |= UINT32_C(1) << undo;
  }
  fprintf(out, "  store ptr %s, ptr %%undo.at%u\n  store i32 %d, ptr %%undo.bits%u\n",
          slot.s, undo, bits, undo);
}

/* The way out of a leaf. Positions rise along every way through it, so what was
 * written last is put back first. */
static void fast_undo(FastLoop *l, FILE *out) {
  for (uint32_t n = l->undos; n--;) {
    fprintf(out,
            "  %%u.b%u = load i32, ptr %%undo.bits%u\n"
            "  %%u.a%u = load ptr, ptr %%undo.at%u\n"
            "  %%u.o%u = load i64, ptr %%undo.old%u\n"
            "  switch i32 %%u.b%u, label %%kept%u [i32 128, label %%back%u.128",
            n, n, n, n, n, n, n, n, n);
    int sized = l->undo_sizes >> n & 1;
    for (int bits = 8; sized && bits <= 64; bits *= 2) {
      fprintf(out, " i32 %d, label %%back%u.%d", bits, n, bits);
    }
    fprintf(out,
            "]\nback%u.128:\n  %%u.t%u = load i32, ptr %%undo.tag%u\n"
            "  store i32 %%u.t%u, ptr %%u.a%u, !tbaa !14\n"
            "  %%u.p%u = getelementptr %%Value, ptr %%u.a%u, i64 0, i32 1\n"
            "  store i64 %%u.o%u, ptr %%u.p%u, !tbaa !14\n  br label %%kept%u\n",
            n, n, n, n, n, n, n, n, n, n);
    for (int bits = 8; sized && bits <= 64; bits *= 2) {
      fprintf(out, "back%u.%d:\n", n, bits);
      if (bits < 64) {
        fprintf(out,
                "  %%u.x%u.%d = trunc i64 %%u.o%u to i%d\n"
                "  store i%d %%u.x%u.%d, ptr %%u.a%u, align 1, !tbaa !12\n",
                n, bits, n, bits, bits, n, bits, n);
      } else {
        fprintf(out, "  store i64 %%u.o%u, ptr %%u.a%u, align 1, !tbaa !12\n", n, n);
      }
      fprintf(out, "  br label %%kept%u\n", n);
    }
    fprintf(out, "kept%u:\n", n);
  }
}

static void fast_put(FastLoop *l, uint32_t pc) {
  FILE *out = l->out;
  const FastWeb *s = fast_at(l, pc, 2);
  uint32_t web = fast_number(l, fast_at(l, pc, 0));
  if (l->leaf) {
    fast_view(l, l->webs + web);
  }
  FastText i = fast_index(l, pc, 1, web), place;
  /* A value that is no number only goes into an array. */
  FastPair v = fast_pair(l, pc, 2);
  uint32_t undo = l->undos++;
  int only = fast_steady(l, pc) ? l->kind : 0, value = s->cls <= FAST_BOOL && !l->leaf;
  uint32_t n;
  if (value) {
    /* Most likely into a list. The others take numbers only. */
    FastText kind = fast_emit(l, "load i32, ptr %%kind%u", web);
    place = fast_emit(l, "load ptr, ptr %%place%u", web);
    n = l->names++;
    only = FAST_DENSE;
    fprintf(out,
            "  %%dense%u = icmp eq i32 %s, %d\n"
            "  br i1 %%dense%u, label %%k%d.%u, label %%other%u, !prof !8\nother%u:\n",
            n, kind.s, FAST_DENSE, n, FAST_DENSE, n, n, n);
    fast_check(l, fast_emit(l,
                            "call i1 @zx_fast_put(i32 %s, ptr %s, i64 %s, i32 %s, i64 "
                            "%s)",
                            kind.s, place.s, i.s, v.tag.s, v.payload.s));
    fprintf(out, "  br label %%join%u\n", n);
  } else {
    n = fast_kinds(l, web, &place, only);
  }
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    if (only && only != k) {
      continue;
    }
    const char *type = element_type(k);
    fprintf(out, "k%d.%u:\n", k, n);
    FastText x;
    if (fast_whole_class(s) && k < ZX_TA_F32) {
      x = fast_int(l, pc, 2);
      if (k == ZX_TA_CLAMPED) {
        x = fast_emit(l, "call i64 @llvm.smax.i64(i64 %s, i64 0)", x.s);
        x = fast_emit(l, "call i64 @llvm.smin.i64(i64 %s, i64 255)", x.s);
      }
      x = fast_emit(l, "trunc i64 %s to %s", x.s, type);
    } else {
      if (s->cls <= FAST_BOOL) {
        fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_NUMBER));
      }
      x = fast_emit(l, "bitcast i64 %s to double", v.payload.s);
      if (k == ZX_TA_F32) {
        x = fast_emit(l, "fptrunc double %s to float", x.s);
      } else if (k == ZX_TA_CLAMPED) {
        FastText above = fast_emit(l, "fcmp ogt double %s, 0.0", x.s);
        x = fast_emit(l, "select i1 %s, double %s, double 0.0", above.s, x.s);
        FastText below = fast_emit(l, "fcmp olt double %s, 255.0", x.s);
        x = fast_emit(l, "select i1 %s, double %s, double 255.0", below.s, x.s);
        x = fast_emit(l, "fadd double %s, 0x4330000000000000", x.s);
        x = fast_emit(l, "fsub double %s, 0x4330000000000000", x.s);
        x = fast_emit(l, "fptoui double %s to i8", x.s);
      } else if (k != ZX_TA_F64) {
        FastText low = fast_emit(l, "fcmp oge double %s, 0xC3E0000000000000", x.s);
        FastText high = fast_emit(l, "fcmp olt double %s, 0x43E0000000000000", x.s);
        fast_check(l, fast_emit(l, "and i1 %s, %s", low.s, high.s));
        x = fast_emit(l, "fptosi double %s to i64", x.s);
        x = fast_emit(l, "trunc i64 %s to %s", x.s, type);
      }
    }
    FastText slot =
        fast_emit(l, "getelementptr %s, ptr %s, i64 %s", type, place.s, i.s);
    fast_remember(l, undo, slot, k);
    fprintf(out, "  store %s %s, ptr %s, align 1, !tbaa !12\n  br label %%join%u\n",
            type, x.s, slot.s, n);
  }
  if (only && only != FAST_DENSE) {
    fprintf(out, "join%u:\n", n);
    return;
  }
  fprintf(out, "k%d.%u:\n", FAST_DENSE, n);
  FastText slot = fast_emit(l, "getelementptr %%Value, ptr %s, i64 %s", place.s, i.s);
  FastText tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
  fast_check(l, fast_emit(l, "icmp ne i32 %s, %u", tag.s, ZX_VOID));
  FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
  fast_remember(l, undo, slot, FAST_DENSE);
  fprintf(out,
          "  store i32 %s, ptr %s, !tbaa !14\n  store i64 %s, ptr %s, !tbaa !14\n"
          "  br label %%join%u\njoin%u:\n",
          v.tag.s, slot.s, v.payload.s, at.s, n, n);
}

/* Read or write a record's field at the place found for it. */
static void fast_member(FastLoop *l, uint32_t pc) {
  int read = l->f->code[pc].op == ZX_OP_GET;
  uint32_t outer = l->leaf ? FAST_NONE : fast_outer(l, pc);
  if (outer != FAST_NONE && l->kept[outer]) {
    if (read) {
      fast_set_double(l, fast_at(l, pc, 0),
                      fast_emit(l, "load double, ptr %%kept%u", outer));
    } else {
      fprintf(l->out, "  store double %s, ptr %%kept%u\n", fast_double(l, pc, 2).s,
              outer);
    }
    return;
  }
  uint32_t text = fast_text(l, pc, read ? 2 : 1);
  uint32_t n = fast_field(l, fast_at(l, pc, read), text, 0);
  FastText slot =
      l->leaf ? fast_place(l, n) : fast_emit(l, "load ptr, ptr %%field%u", n);
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", slot.s));
  FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
  if (read) {
    FastPair v;
    v.tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
    v.payload = fast_emit(l, "load i64, ptr %s, !tbaa !14", at.s);
    fast_set_pair(l, fast_at(l, pc, 0), v);
  } else {
    FastPair v = fast_pair(l, pc, 2);
    fast_remember(l, l->undos++, slot, FAST_DENSE);
    fprintf(l->out,
            "  store i32 %s, ptr %s, !tbaa !14\n  store i64 %s, ptr %s, !tbaa !14\n",
            v.tag.s, slot.s, v.payload.s, at.s);
  }
}

static void fast_length(FastLoop *l, uint32_t pc) {
  uint32_t web = fast_number(l, fast_at(l, pc, 1));
  if (l->leaf) {
    fast_view(l, l->webs + web);
  }
  FastText kind = fast_emit(l, "load i32, ptr %%kind%u", web);
  fast_check(l, fast_emit(l, "icmp uge i32 %s, %d", kind.s, FAST_DENSE));
  FastText n = fast_emit(l, "load i64, ptr %%length%u", web);
  fast_set_int(l, fast_at(l, pc, 0), n, 0, INT32_MAX);
}

static int fast_integral(const FastLoop *l, uint32_t pc, uint32_t k) {
  double c;
  return fast_constant(l, pc, k, &c) ? c >= INT32_MIN && c <= INT32_MAX && trunc(c) == c
                                     : fast_whole_class(fast_at(l, pc, k));
}

/* Compare an integer with a number that the loop never changes: against the
 * integer next to it, found once before the loop. */
static int fast_bound(FastLoop *l, uint32_t pc, FILE *before, FastText *result) {
  const uint32_t *a = l->f->code[pc].args;
  const FastWeb *x = fast_at(l, pc, 2), *y = fast_at(l, pc, 3);
  int left = fast_whole_class(x); /* The integer is the left operand. */
  const FastWeb *b = left ? y : x;
  b = fast_origin(l, b);
  if (b->set || b->cls != FAST_NUMBER || a[1] < 8) {
    return 0;
  }
  /* As if the integer were always on the left. */
  static const uint32_t mirrored[] = {10, 11, 8, 9};
  uint32_t k = left ? a[1] : mirrored[a[1] - 8], n = l->names++;
  int less = k <= 9;
  static const char *const compare[] = {"slt", "sle", "sgt", "sge"};
  fprintf(before,
          "  %%n%u = load double, ptr %%w%u\n"
          "  %%r%u = call double @llvm.%s.f64(double %%n%u)\n"
          "  %%i%u = call i64 @llvm.fptosi.sat.i64.f64(double %%r%u)\n"
          "  %%o%u = fcmp uno double %%n%u, 0.0\n"
          "  %%bound%u = select i1 %%o%u, i64 %s, i64 %%i%u\n",
          n, fast_number(l, b), n, k == 8 || k == 11 ? "ceil" : "floor", n, n, n, n, n,
          n, n, less ? "-9223372036854775808" : "9223372036854775807", n);
  FastText i = fast_int(l, pc, left ? 2 : 3);
  if (!less || (left ? x : y)->cls != FAST_INT) {
    *result = fast_emit(l, "icmp %s i64 %s, %%bound%u", compare[k - 8], i.s, n);
    return 1;
  }
  /* Compare with what 32 bits can hold, so that the next step needs no check. A loop
     that goes on beyond that leaves here. */
  fprintf(before, "  %%near%u = call i64 @llvm.smin.i64(i64 %%bound%u, i64 %d)\n", n, n,
          INT32_MAX - (k == 9));
  fprintf(l->out,
          "  %%in%u = icmp %s i64 %s, %%near%u\n"
          "  br i1 %%in%u, label %%on%u, label %%end%u, !prof !8\nend%u:\n"
          "  %%far%u = icmp %s i64 %s, %%bound%u\n"
          "  br i1 %%far%u, label %s, label %%on%u\non%u:\n",
          n, compare[k - 8], i.s, n, n, n, n, n, n, compare[k - 8], i.s, n, n,
          fast_leave(l).s, n, n);
  *result = fast_text_of("%%in%u", n);
  return 1;
}

/* Whether operand K always is null, or always undefined. */
static int fast_nothing(const FastLoop *l, uint32_t pc, uint32_t k) {
  const FastWeb *w = fast_origin(l, fast_at(l, pc, k));
  uint32_t op = w->defs == 1 && !w->entry ? l->f->code[w->def].op : ZX_OP_MOVE;
  return op == ZX_OP_NULL || op == ZX_OP_UNDEFINED;
}

/* Whether two numbers or two texts have the order that PC asks for. */
static FastText fast_order(FastLoop *l, uint32_t pc) {
  static const char *const real[] = {"olt", "ole", "ogt", "oge"};
  uint32_t op = l->f->code[pc].args[1], n = l->names++;
  FastPair p = fast_pair(l, pc, 2), q = fast_pair(l, pc, 3);
  FastText x = fast_emit(l, "icmp eq i32 %s, %u", p.tag.s, ZX_NUMBER);
  FastText y = fast_emit(l, "icmp eq i32 %s, %u", q.tag.s, ZX_NUMBER);
  x = fast_emit(l, "and i1 %s, %s", x.s, y.s);
  fprintf(l->out,
          "  br i1 %s, label %%numbers%u, label %%texts%u, !prof !8\nnumbers%u:\n", x.s,
          n, n, n);
  x = fast_emit(l, "bitcast i64 %s to double", p.payload.s);
  y = fast_emit(l, "bitcast i64 %s to double", q.payload.s);
  x = fast_emit(l, "fcmp %s double %s, %s", real[op - 8], x.s, y.s);
  fprintf(l->out, "  br label %%ordered%u\ntexts%u:\n", n, n);
  y = fast_emit(l, "call i32 @zx_fast_texts(i32 %s, i64 %s, i32 %s, i64 %s, i32 %u)",
                p.tag.s, p.payload.s, q.tag.s, q.payload.s, op);
  fast_check(l, fast_emit(l, "icmp sge i32 %s, 0", y.s));
  y = fast_emit(l, "icmp ne i32 %s, 0", y.s);
  fprintf(l->out, "  br label %%text%u\ntext%u:\n  br label %%ordered%u\nordered%u:\n",
          n, n, n, n);
  return fast_emit(l, "phi i1 [%s, %%numbers%u], [%s, %%text%u]", x.s, n, y.s, n);
}

static void fast_compare(FastLoop *l, uint32_t pc, FILE *before) {
  const uint32_t *a = l->f->code[pc].args;
  const FastWeb *d = fast_at(l, pc, 0), *x = fast_at(l, pc, 2), *y = fast_at(l, pc, 3);
  static const char *const whole[] = {"eq", "ne", "slt", "sle", "sgt", "sge"};
  static const char *const real[] = {"oeq", "une", "olt", "ole", "ogt", "oge"};
  FastText result;
  /* An order asks for numbers, also of a value that is only checked here. */
  int values =
      a[1] >= 8 && l->leaf &&
      ((x->cls == FAST_VALUE && !x->late) || (y->cls == FAST_VALUE && !y->late));
  if (values) {
    fast_set_bool(l, d, fast_order(l, pc));
    return;
  }
  if (a[1] >= 8 || (fast_number_class(x) && fast_number_class(y))) {
    int left = fast_integral(l, pc, 2), right = fast_integral(l, pc, 3);
    if (left && right) {
      FastText p = fast_int(l, pc, 2), q = fast_int(l, pc, 3);
      result = fast_emit(l, "icmp %s i64 %s, %s", whole[a[1] - 6], p.s, q.s);
    } else if (left == right || !fast_bound(l, pc, before, &result)) {
      FastText p = fast_double(l, pc, 2), q = fast_double(l, pc, 3);
      result = fast_emit(l, "fcmp %s double %s, %s", real[a[1] - 6], p.s, q.s);
    }
    fast_set_bool(l, d, result);
    return;
  }
  /* Numbers and truth values compare by value, objects by identity. Texts and
     large integers may be equal without being the same. */
  FastPair p = fast_pair(l, pc, 2), q = fast_pair(l, pc, 3);
  if (fast_nothing(l, pc, 2) || fast_nothing(l, pc, 3)) {
    result = fast_emit(l, "icmp eq i32 %s, %s", p.tag.s, q.tag.s);
  } else {
    result = fast_emit(l, "call i32 @zx_fast_same(i32 %s, i64 %s, i32 %s, i64 %s)",
                       p.tag.s, p.payload.s, q.tag.s, q.payload.s);
    fast_check(l, fast_emit(l, "icmp sge i32 %s, 0", result.s));
    result = fast_emit(l, "icmp ne i32 %s, 0", result.s);
  }
  if (a[1] == 7) {
    result = fast_emit(l, "xor i1 %s, true", result.s);
  }
  fast_set_bool(l, d, result);
}

static void fast_arithmetic(FastLoop *l, uint32_t pc, FILE *before) {
  const uint32_t *a = l->f->code[pc].args;
  const FastWeb *d = fast_at(l, pc, 0);
  uint32_t k = a[1];
  double low, high, c;
  if (k >= 6 && k <= 11) {
    fast_compare(l, pc, before);
    return;
  }
  int able = fast_whole(l, pc, &low, &high);
  if (k >= 12) {
    static const char *const word[] = {"and", "or", "xor", "shl", "ashr", "lshr"};
    FastText x = fast_word(l, pc, 2), y = fast_word(l, pc, 3);
    if (k >= 15) {
      y = fast_emit(l, "and i32 %s, 31", y.s);
    }
    x = fast_emit(l, "%s i32 %s, %s", word[k - 12], x.s, y.s);
    x = fast_emit(l, "%cext i32 %s to i64", k == 17 ? 'z' : 's', x.s);
    fast_set_int(l, d, x, low, high);
    return;
  }
  if (!fast_whole_class(d)) {
    static const char *const real[] = {"fadd", "fsub", "fmul", "fdiv", "frem"};
    FastText x, y;
    if (k == 4 && able && fast_constant(l, pc, 3, &c) && c) {
      x = fast_int(l, pc, 2);
      y = fast_int(l, pc, 3);
      y = fast_emit(l, "srem i64 %s, %s", x.s, y.s);
      if (!(d->wants & WANTS_SIGN) || fast_at(l, pc, 2)->low >= 0) {
        fast_set_int(l, d, y, low, high);
        return;
      }
      /* Nothing left of something negative is a negative zero. */
      x = fast_emit(l, "sitofp i64 %s to double", x.s);
      y = fast_emit(l, "sitofp i64 %s to double", y.s);
      fast_set_double(l, d,
                      fast_emit(l,
                                "call double @llvm.copysign.f64(double %s, double %s)",
                                y.s, x.s));
      return;
    }
    x = fast_double(l, pc, 2);
    y = fast_double(l, pc, 3);
    fast_set_double(l, d, fast_emit(l, "%s double %s, %s", real[k], x.s, y.s));
    return;
  }
  FastText x = fast_int(l, pc, 2), y = fast_int(l, pc, 3), r;
  static const char *const whole[] = {"add", "sub", "mul"};
  int narrow = fast_at(l, pc, 2)->cls == FAST_INT && fast_at(l, pc, 3)->cls == FAST_INT;
  if (k == 3) {
    if (d->wants & WANTS_EXACT) {
      FastText rest = fast_emit(l, "srem i64 %s, %s", x.s, y.s);
      fast_check(l, fast_emit(l, "icmp eq i64 %s, 0", rest.s));
    }
    r = fast_emit(l, "sdiv i64 %s, %s", x.s, y.s);
  } else if (k == 4) {
    if (!(fast_constant(l, pc, 3, &c) && c)) {
      fast_check(l, fast_emit(l, "icmp ne i64 %s, 0", y.s));
    }
    r = fast_emit(l, "srem i64 %s, %s", x.s, y.s);
    if (d->wants & WANTS_SIGN && fast_at(l, pc, 2)->low < 0) {
      FastText some = fast_emit(l, "icmp ne i64 %s, 0", r.s);
      FastText plus = fast_emit(l, "icmp sge i64 %s, 0", x.s);
      fast_check(l, fast_emit(l, "or i1 %s, %s", some.s, plus.s));
    }
  } else if (d->cls == FAST_INT && narrow && (low < INT32_MIN || high > INT32_MAX)) {
    /* The processor tells whether 32 bits were enough. */
    FastText p = fast_word(l, pc, 2), q = fast_word(l, pc, 3);
    FastText both =
        fast_emit(l, "call {i32, i1} @llvm.s%s.with.overflow.i32(i32 %s, i32 %s)",
                  whole[k], p.s, q.s);
    FastText over = fast_emit(l, "extractvalue {i32, i1} %s, 1", both.s);
    fast_check(l, fast_emit(l, "xor i1 %s, true", over.s));
    r = fast_emit(l, "extractvalue {i32, i1} %s, 0", both.s);
    r = fast_emit(l, "sext i32 %s to i64", r.s);
    low = INT32_MIN;
    high = INT32_MAX;
  } else if (low < -0x1p62 || high > 0x1p62) {
    FastText both =
        fast_emit(l, "call {i64, i1} @llvm.s%s.with.overflow.i64(i64 %s, i64 %s)",
                  whole[k], x.s, y.s);
    FastText over = fast_emit(l, "extractvalue {i64, i1} %s, 1", both.s);
    fast_check(l, fast_emit(l, "xor i1 %s, true", over.s));
    r = fast_emit(l, "extractvalue {i64, i1} %s, 0", both.s);
  } else {
    r = fast_emit(l, "%s nsw i64 %s, %s", whole[k], x.s, y.s);
  }
  if (k == 2 && d->wants & WANTS_SIGN) {
    /* Zero times something negative is a negative zero. */
    const FastWeb *p = fast_at(l, pc, 2), *q = fast_at(l, pc, 3);
    if (p->low < 0 || q->low < 0) {
      FastText some = fast_emit(l, "icmp ne i64 %s, 0", r.s);
      FastText signs = fast_emit(l, "or i64 %s, %s", x.s, y.s);
      FastText plus = fast_emit(l, "icmp sge i64 %s, 0", signs.s);
      fast_check(l, fast_emit(l, "or i1 %s, %s", some.s, plus.s));
    }
  }
  fast_set_int(l, d, r, low, high);
}

/* Give D the number that a word means, with or without a sign. */
static void fast_widen(FastLoop *l, const FastWeb *d, FastText x, int sign) {
  x = fast_emit(l, "%cext i32 %s to i64", sign ? 's' : 'z', x.s);
  fast_set_int(l, d, x, sign ? INT32_MIN : 0, sign ? INT32_MAX : UINT32_MAX);
}

static void fast_words(FastLoop *l, uint32_t pc) {
  const uint32_t *a = l->f->code[pc].args;
  const FastWeb *d = fast_at(l, pc, 0);
  FastText x = fast_word(l, pc, 3), y;
  if (a[1] == ZX01_CONVERT) {
    fast_widen(l, d, x, a[2] == 3);
    return;
  }
  if (a[1] == ZX01_NEG) {
    fast_set_word(l, d, fast_emit(l, "sub i32 0, %s", x.s));
    return;
  }
  y = fast_word(l, pc, 4);
  if (a[1] == ZX01_COMPARE) {
    static const char *const preds[] = {"eq",  "ne",  "slt", "sle", "sgt",
                                        "sge", "ult", "ule", "ugt", "uge"};
    fast_set_bool(l, d, fast_emit(l, "icmp %s i32 %s, %s", preds[a[2]], x.s, y.s));
    return;
  }
  int shift = a[1] == ZX01_SHL || a[1] == ZX01_LSHR || a[1] == ZX01_ASHR;
  if (shift) {
    y = fast_emit(l, "and i32 %s, 31", y.s);
  }
  const char *name = a[1] == ZX01_ADD    ? "add"
                     : a[1] == ZX01_SUB  ? "sub"
                     : a[1] == ZX01_MUL  ? "mul"
                     : a[1] == ZX01_BAND ? "and"
                     : a[1] == ZX01_BOR  ? "or"
                     : a[1] == ZX01_XOR  ? "xor"
                     : a[1] == ZX01_SHL  ? "shl"
                     : a[1] == ZX01_LSHR ? "lshr"
                                         : "ashr";
  fast_set_word(l, d, fast_emit(l, "%s i32 %s, %s", name, x.s, y.s));
}

/* Round the quotient of two whole numbers as part of its division. */
static int fast_rounded(FastLoop *l, uint32_t pc) {
  uint32_t from = fast_quotient(l, pc), way = l->f->code[pc].args[2];
  if (from == FAST_NONE || !fast_whole_class(fast_at(l, from, 2))) {
    return 0;
  }
  const FastWeb *d = fast_at(l, pc, 0), *n = fast_at(l, from, 2);
  FastText x = fast_int(l, from, 2), c = fast_int(l, from, 3), q, rest, more;
  double low, high;
  q = fast_emit(l, "sdiv i64 %s, %s", x.s, c.s);
  if (way != ZX01_TRUNC && (way == ZX01_CEIL || n->low < 0)) {
    rest = fast_emit(l, "srem i64 %s, %s", x.s, c.s);
    more = fast_emit(l, "icmp s%s i64 %s, 0", way == ZX01_CEIL ? "gt" : "lt", rest.s);
    more = fast_emit(l, "zext i1 %s to i64", more.s);
    q = fast_emit(l, "%s i64 %s, %s", way == ZX01_CEIL ? "add" : "sub", q.s, more.s);
  }
  if (way != ZX01_FLOOR && d->wants & WANTS_SIGN && n->low < 0) {
    /* What is left of something negative is a negative zero. */
    FastText some = fast_emit(l, "icmp ne i64 %s, 0", q.s);
    FastText plus = fast_emit(l, "icmp sge i64 %s, 0", x.s);
    fast_check(l, fast_emit(l, "or i1 %s, %s", some.s, plus.s));
  }
  fast_quotients(l, pc, from, &low, &high);
  fast_set_int(l, d, q, low, high);
  return 1;
}

static void fast_unary(FastLoop *l, uint32_t pc) {
  const uint32_t *a = l->f->code[pc].args;
  const FastWeb *d = fast_at(l, pc, 0), *s = fast_at(l, pc, 2);
  double low, high;
  if (!a[1]) {
    FastText x = fast_truth(l, pc, 2);
    fast_set_bool(l, d, fast_emit(l, "xor i1 %s, true", x.s));
  } else if (a[1] == 2) {
    fast_copy(l, pc, 2);
  } else if (a[1] == 3) {
    FastText x = fast_word(l, pc, 2);
    x = fast_emit(l, "xor i32 %s, -1", x.s);
    fast_set_int(l, d, fast_emit(l, "sext i32 %s to i64", x.s), INT32_MIN, INT32_MAX);
  } else if (fast_whole_class(d)) {
    FastText x = fast_int(l, pc, 2);
    if (d->wants & WANTS_SIGN && s->low <= 0 && s->high >= 0) {
      fast_check(l, fast_emit(l, "icmp ne i64 %s, 0", x.s));
    }
    fast_whole(l, pc, &low, &high);
    fast_set_int(l, d, fast_emit(l, "sub i64 0, %s", x.s), low, high);
  } else {
    FastText x = fast_double(l, pc, 2);
    fast_set_double(l, d, fast_emit(l, "fneg double %s", x.s));
  }
}

static void fast_call(FastLoop *l, uint32_t pc);
static void fast_instance(FastLoop *l, uint32_t pc);
static FastText fast_admission(FastLoop *l);

/* Room for the values of a new record or array, by the position that makes it. */
static void fast_room(FastLoop *l, uint32_t pc, uint32_t size) {
  for (uint32_t n = 0; n < l->made_count; n++) {
    if (l->made_at[n] == pc) {
      return; /* The blocks for another kind of array have it already. */
    }
  }
  if (l->made_count == FAST_SOURCES) {
    zx_error("too many new values in a native loop");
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

/* Give a new record or array the values that wait in ROOM. */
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
      fast_emit(l, "call ptr @zx_fast_made(ptr %%ctx, i32 %u, ptr %s, i32 %u)",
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
    FastText made =
        fast_emit(l, "call ptr @zx_fast_made(ptr %%ctx, i32 %u, ptr null, i32 %u)",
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

/* Assign a captured variable or one of a module, and remember what it held. */
static void fast_assign(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t n = l->names++;
  FastPair v = fast_pair(l, pc, op->count - 1);
  if (op->op == ZX_OP_CAPTURE_SET) {
    fprintf(l->out,
            "  %%place%u.v = call ptr @zx_capture_place(ptr %%callee, i32 %u)\n", n,
            op->args[0]);
    fast_check(l, fast_emit(l, "icmp ne ptr %%place%u.v, null", n));
  } else {
    fprintf(l->out, "  %%place%u.v = call ptr @zx_fast_variable(ptr %%ctx, ", n);
    fast_indices(l, op->args, 2);
    fputs(")\n", l->out);
  }
  FastText place = fast_text_of("%%place%u.v", n);
  fast_remember(l, l->undos++, place, FAST_DENSE);
  FastText at = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", place.s);
  fprintf(l->out,
          "  store i32 %s, ptr %s, !tbaa !14\n  store i64 %s, ptr %s, !tbaa !14\n",
          v.tag.s, place.s, v.payload.s, at.s);
}

static void fast_operation(FastLoop *l, uint32_t pc, FILE *before) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  uint32_t from;
  if (l->makes && l->makes[pc]) {
    if (l->makes[pc] >= MAKES_FIELD) {
      fast_instance(l, pc);
    }
    return;
  }
  switch (op->op) {
  case ZX_OP_OBJECT:
  case ZX_OP_ARRAY:
    fast_literal_value(l, pc);
    break;
  case ZX_OP_LINE:
    if (l->leaf) {
      return;
    }
    fprintf(l->out,
            "  store ptr getelementptr (i32, ptr @args%u, i32 %u), ptr %%line\n",
            l->e->id, operands(l->e, op));
    return;
  case ZX_OP_MOVE:
    if (a[0] == a[1]) {
      return;
    }
    fast_copy(l, pc, 1);
    break;
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    fast_call(l, pc);
    break;
  case ZX_OP_RETURN: {
    FastPair v = fast_pair(l, pc, 0);
    FastText r = fast_emit(l, "insertvalue {i32, i64} poison, i32 %s, 0", v.tag.s);
    r = fast_emit(l, "insertvalue {i32, i64} %s, i64 %s, 1", r.s, v.payload.s);
    fprintf(l->out, "  ret {i32, i64} %s\n", r.s);
    return;
  }
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_GLOBAL_SET:
    fast_assign(l, pc);
    return;
  case ZX_OP_STRING:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_ARGUMENT:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_NULL:
  case ZX_OP_UNDEFINED: {
    const FastWeb *d = fast_at(l, pc, 0);
    if (fast_source(op)) {
      fast_copy(l, pc, 1);
    } else if (op->op == ZX_OP_NUMBER) {
      uint64_t bits = ((uint64_t)a[2] << 32) | a[1];
      uint32_t word;
      double c;
      memcpy(&c, &bits, sizeof c);
      if (d->cls == FAST_WORD && const_word(bits, &word)) {
        fast_set_word(l, d, fast_text_of("%" PRId64, zx_i32_signed(word)));
      } else if (fast_whole_class(d)) {
        fast_set_int(l, d, fast_text_of("%" PRId64, (int64_t)c), c, c);
      } else {
        fast_set_double(l, d, fast_literal(c));
      }
    } else if (op->op == ZX_OP_BOOLEAN) {
      fast_set_bool(l, d, fast_text_of("%s", a[1] ? "true" : "false"));
    } else {
      FastPair v = {fast_text_of("%u", op->op == ZX_OP_NULL ? ZX_NULL : ZX_VOID),
                    fast_text_of("0")};
      fast_set_pair(l, d, v);
    }
    break;
  }
  case ZX_OP_GET:
    if (!fast_text(l, pc, 2)) {
      fast_get(l, pc);
    } else if (fast_names(l, fast_text(l, pc, 2), "length")) {
      fast_length(l, pc);
    } else {
      fast_member(l, pc);
    }
    break;
  case ZX_OP_SET:
    if (!fast_text(l, pc, 1)) {
      fast_put(l, pc);
    } else {
      fast_member(l, pc);
    }
    return;
  case ZX_OP_ARITH:
    fast_arithmetic(l, pc, before);
    return;
  case ZX_OP_UNARY:
    fast_unary(l, pc);
    return;
  case ZX_OP_TYPED_UNBOX:
    if (a[1] == ZX01_BOOL && fast_at(l, pc, 2)->cls == FAST_VALUE) {
      FastPair v = fast_pair(l, pc, 2);
      fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_BOOLEAN));
    }
    fast_copy(l, pc, 2);
    return;
  case ZX_OP_TYPED: {
    if (fast_rounded(l, pc)) {
      return;
    }
    FastText x = fast_double(l, pc, 3);
    fast_set_double(
        l, fast_at(l, pc, 0),
        fast_emit(l, "call double @llvm.%s.f64(double %s)", float_function(a[2]), x.s));
    return;
  }
  case ZX_OP_TYPED_CONVERT:
    if (fast_widens(op)) {
      fast_widen(l, fast_at(l, pc, 0), fast_word(l, pc, 4), a[1] == 3);
    } else {
      fast_set_word(l, fast_at(l, pc, 0), fast_word(l, pc, 4));
    }
    return;
  case ZX_OP_I32:
    fast_words(l, pc);
    return;
  case ZX_OP_TYPED_SELECT: {
    uint32_t n = l->names++;
    if (fast_at(l, pc, 1)->cls == FAST_VALUE) {
      FastPair v = fast_pair(l, pc, 1);
      fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_BOOLEAN));
    }
    FastText x = fast_truth(l, pc, 1);
    fprintf(l->out, "  br i1 %s, label %%yes%u, label %%no%u\nyes%u:\n", x.s, n, n, n);
    fast_copy(l, pc, 2);
    fprintf(l->out, "  br label %%done%u\nno%u:\n", n, n);
    fast_copy(l, pc, 3);
    fprintf(l->out, "  br label %%done%u\ndone%u:\n", n, n);
    break;
  }
  default:
    return;
  }
  /* The value may be an array or a record. */
  from = fast_copied(l, pc);
  if (from && fast_web(l, from)->cls == FAST_VALUE) {
    if (fast_at(l, pc, 0)->cls == FAST_VALUE) {
      fast_look_copy(l, fast_at(l, pc, 0), fast_web(l, from));
    }
  } else {
    fast_look(l, fast_at(l, pc, 0));
  }
}

static FastText fast_way(const FastLoop *l, uint32_t from, uint32_t to) {
  if (l->leaf && (to <= from || l->in[l->flow->block[to]] != 1)) {
    return fast_text_of("%%refuse");
  }
  if (!l->in[l->flow->block[to]]) {
    zx_error("the fast loop at %u in function %u goes to %u, which it has not written",
             l->head, l->e->id, to);
  }
  return l->in[l->flow->block[to]] != 1 ? fast_text_of("%%past%u", to)
         : l->kind                      ? fast_text_of("%%b%u.%d", to, l->kind)
                                        : fast_text_of("%%b%u", to);
}

static void fast_blocks(FastLoop *l, FILE *before) {
  for (uint32_t start = l->head; start < l->end; start = fast_block_end(l, start)) {
    if (!fast_inside(l, start)) {
      continue;
    }
    uint32_t end = fast_block_end(l, start);
    const ZxInstruction *last = l->f->code + end - 1;
    memcpy(l->now, l->entry + (size_t)l->flow->block[start] * l->registers,
           l->registers * sizeof *l->now);
    fprintf(l->out, l->kind ? "b%u.%d:\n" : "b%u:\n", start, l->kind);
    l->safe = FAST_NONE;
    for (uint32_t pc = start; pc < end; pc++) {
      l->pc = pc;
      if (l->f->code[pc].op != ZX_OP_JUMP && l->f->code[pc].op != ZX_OP_BRANCH) {
        fast_operation(l, pc, before);
      } else if (last->op == ZX_OP_BRANCH) {
        FastText x = fast_truth(l, pc, 0);
        fprintf(l->out, "  br i1 %s, label %s, label %s\n", x.s, fast_way(l, pc, end).s,
                fast_way(l, pc, last->args[1]).s);
      }
      if (!l->leaf && fast_settles(l, pc)) {
        l->safe = FAST_NONE;
      }
      fast_step(l, pc, l->now);
    }
    if (last->op != ZX_OP_BRANCH && last->op != ZX_OP_RETURN) {
      fprintf(l->out, "  br label %s\n",
              fast_way(l, end - 1, last->op == ZX_OP_JUMP ? last->args[0] : end).s);
    }
  }
}

/* Start a variable with a value from outside. */
static void fast_take(FastLoop *l, const FastWeb *w, FastPair v) {
  if (w->cls == FAST_INT) {
    fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", v.tag.s, ZX_NUMBER));
    FastText x = fast_emit(l, "bitcast i64 %s to double", v.payload.s);
    x = fast_whole_of(l, x, 1);
    fprintf(l->out, "  store i32 %s, ptr %%w%u\n", x.s, fast_number(l, w));
  } else {
    fast_set_pair(l, w, v);
  }
}

/* Take in the registers, and what stays the same for as long as the loop runs. */
static void fast_enter(FastLoop *l) {
  FILE *out = l->out;
  uint32_t frame = l->f->registers - l->code->homes;
  l->pc = FAST_NONE;
  for (uint32_t k = 0; l->leaf && k < l->f->arity; k++) {
    if (l->f->parameters[k] != 255) {
      fast_check(l, fast_emit(l, "icmp eq i32 %%tag.%u, %u", k, l->f->parameters[k]));
    }
  }
  if (!l->leaf && l->calls) {
    /* The limits of calls hold as if they had frames. */
    fast_check(l, fast_admission(l));
  }
  for (uint32_t r = 0; r < l->registers; r++) {
    const FastWeb *w = fast_web(l, r + 1);
    if (!w->entry) {
      continue;
    }
    uint32_t n = l->names++;
    FastPair v;
    if (l->leaf && (r < l->f->registers ||
                    l->sources[r - l->f->registers]->op == ZX_OP_ARGUMENT)) {
      uint32_t k = r < l->f->registers ? 0 : l->sources[r - l->f->registers]->args[1];
      v.tag = r < l->f->registers ? fast_text_of("%u", ZX_VOID)
                                  : fast_text_of("%%tag.%u", k);
      v.payload =
          r < l->f->registers ? fast_text_of("0") : fast_text_of("%%bits.%u", k);
      fast_take(l, w, v);
      continue;
    }
    if (r < l->f->registers) {
      fprintf(out, "  %%s%u = getelementptr %%Value, ptr %%%s, i32 %u\n", n,
              r < frame ? "regs" : "homes", r < frame ? r : r - frame);
    } else {
      const ZxInstruction *op = l->sources[r - l->f->registers];
      if (op->op == ZX_OP_CAPTURE_GET) {
        if (l->leaf) {
          fprintf(out, "  %%callee%u = getelementptr %%Value, ptr %%callee, i32 0\n",
                  n);
        } else {
          fprintf(out,
                  "  %%callee%u = getelementptr %%Context, ptr %%ctx, i32 0, i32 0, "
                  "i32 1\n",
                  n);
        }
        fprintf(out,
                "  %%c%u = call i1 @zx_read_capture(ptr %%callee%u, ptr %%once%u, ", n,
                n, r - l->f->registers);
        fast_indices(l, op->args, op->count);
        fputs(")\n", out);
        fast_check(l, fast_text_of("%%c%u", n));
      } else {
        fprintf(out, "  call void @zx_load_%s(ptr %%ctx, ptr %%once%u, ",
                op->op == ZX_OP_STRING ? "string" : "global", r - l->f->registers);
        fast_indices(l, op->args + 1, op->count - 1);
        fputs(")\n", out);
      }
      fprintf(out, "  %%s%u = getelementptr %%Value, ptr %%once%u, i32 0\n", n,
              r - l->f->registers);
      if (op->op == ZX_OP_STRING) {
        fprintf(out,
                "  %%q%u = getelementptr %%Value, ptr %%s%u, i32 0, i32 1\n"
                "  %%k%u = load ptr, ptr %%q%u\n  store ptr %%k%u, ptr %%key%u\n",
                n, n, n, n, n, op->args[1]);
      }
    }
    v.tag = fast_emit(l, "load i32, ptr %%s%u", n);
    FastText at = fast_emit(l, "getelementptr %%Value, ptr %%s%u, i32 0, i32 1", n);
    v.payload = fast_emit(l, "load i64, ptr %s", at.s);
    fast_take(l, w, v);
  }
  for (uint32_t r = 0; r < l->registers; r++) {
    if (fast_web(l, r + 1)->entry) {
      fast_look(l, fast_web(l, r + 1));
    }
  }
  for (uint32_t n = 0; n < l->field_count; n++) {
    if (l->kept[n]) {
      FastText slot = fast_emit(l, "load ptr, ptr %%field%u", n);
      fast_check(l, fast_emit(l, "icmp ne ptr %s, null", slot.s));
      FastText tag = fast_emit(l, "load i32, ptr %s, !tbaa !14", slot.s);
      fast_check(l, fast_emit(l, "icmp eq i32 %s, %u", tag.s, ZX_NUMBER));
      slot = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", slot.s);
      slot = fast_emit(l, "load double, ptr %s, !tbaa !14", slot.s);
      fprintf(out, "  store double %s, ptr %%kept%u\n", slot.s, n);
    }
  }
}

typedef struct {
  FILE *stream;
  char *text;
  size_t size;
} FastPart;

/* The variables of a fast loop or a leaf. */
static void fast_variables(FastLoop *l, FILE *out, uint32_t count) {
  static const char *const type[] = {"i32", "i1", "double", "i32", "i32", "i64"};
  for (uint32_t i = 0; i < count; i++) {
    const FastWeb *w = l->webs + i;
    if (!w->used) {
      continue;
    }
    fprintf(out, "  %%w%u = alloca %s\n", i, type[w->cls]);
    if (w->cls == FAST_VALUE) {
      fprintf(out, "  %%x.w%u = alloca i64\n", i);
      if (w->wants & WANTS_VIEW) {
        fprintf(out,
                "  %%kind%u = alloca i32\n  %%length%u = alloca i64\n"
                "  %%place%u = alloca ptr\n",
                i, i, i);
      }
    }
  }
  for (uint32_t n = 0; n < l->source_count; n++) {
    fprintf(out, "  %%once%u = alloca %%Value, align 16\n", n);
    if (l->sources[n]->op == ZX_OP_STRING) {
      fprintf(out, "  %%key%u = alloca ptr\n", l->sources[n]->args[1]);
    }
  }
  for (uint32_t n = 0; n < l->made_count; n++) {
    fprintf(out, "  %%made%u = alloca [%u x %%Value], align 16\n", l->made_at[n],
            l->made_size[n]);
  }
}

static void fast_function(FastLoop *l, FILE *out, const FastPart parts[4],
                          uint32_t count) {
  uint32_t id = l->e->id;
  fprintf(out,
          "@fast_wait_%u_%u = internal global [2 x i32] zeroinitializer, align 4\n"
          "define internal i32 @fast_zx_%u_%u(ptr %%ctx, ptr %%regs, ptr %%homes) "
          "alwaysinline {\nentry:\n",
          id, l->head, id, l->head);
  fast_variables(l, out, count);
  for (uint32_t n = 0; n < l->field_count; n++) {
    fprintf(out, "  %%field%u = alloca ptr\n", n);
    if (l->kept[n]) {
      fprintf(out, "  %%kept%u = alloca double\n", n);
    }
    if (l->names_of[n] & FAST_METHOD) {
      fprintf(out, "  %%like%u = alloca ptr\n  store ptr null, ptr %%like%u\n", n, n);
    }
  }
  if (l->lines) {
    fputs("  %line = alloca ptr\n  store ptr null, ptr %line\n", out);
  }
  fprintf(out,
          "  %%wait = load atomic i32, ptr @fast_wait_%u_%u monotonic, align 4\n"
          "  %%ready = icmp eq i32 %%wait, 0\n"
          "  br i1 %%ready, label %%start, label %%pause\npause:\n"
          "  %%fewer = sub i32 %%wait, 1\n"
          "  store atomic i32 %%fewer, ptr @fast_wait_%u_%u monotonic, align 4\n"
          "  ret i32 0\nrefuse:\n"
          "  call void @zx_fast_wait(ptr @fast_wait_%u_%u)\n  ret i32 0\nstart:\n",
          id, l->head, id, l->head, id, l->head);
  fprintf(out, "%s%s  br label %%b%u\n%s%s}\n", parts[0].text, parts[1].text, l->head,
          parts[2].text, parts[3].text);
  for (uint32_t n = 0; n < l->field_count; n++) {
    if (!(l->names_of[n] & FAST_METHOD)) {
      fprintf(out, "@fast_field_%u_%u_%u = internal global i32 0, align 4\n", id,
              l->head, n);
    }
  }
}

static FastPart fast_part(void) {
  FastPart part = {.stream = host_tmpfile()};
  if (!part.stream) {
    zx_error("cannot create a temporary file");
  }
  return part;
}

static void fast_dispose(FastLoop *l) {
  free(l->start);
  free(l->in);
  free(l->first);
  free(l->operand);
  free(l->web);
  free(l->webs);
  free(l->entry);
  free(l->now);
  free(l->held);
  free(l->live);
  free(l->leave);
  free(l->makes);
  free(l->made);
  free(l);
}

static FastLoop *fast_open(Emitter *e, const ForwardedCode *code, const CopyFlow *flow,
                           uint32_t head) {
  FastLoop *l = calloc(1, sizeof *l);
  if (!l) {
    zx_error("out of memory");
  }
  *l = (FastLoop){.e = e, .code = code, .flow = flow, .f = e->f, .head = head};
  l->order = UINT32_MAX;
  l->start = calloc(flow->count, sizeof *l->start);
  l->in = calloc(flow->count, 1);
  l->first = calloc(FAST_LENGTH + 1, sizeof *l->first);
  if (!l->start || !l->in || !l->first) {
    zx_error("out of memory");
  }
  for (uint32_t pc = e->f->length; pc--;) {
    l->start[flow->block[pc]] = pc;
  }
  return l;
}

/* Find the variables of the blocks that are in, and what each can be. Answers how
 * many there may be, or 0 when the code doesn't suit. */
static uint32_t fast_find(FastLoop *l) {
  const ZxFunction *f = l->f;
  const CopyFlow *flow = l->flow;
  if (!fast_sources(l) ||
      (size_t)flow->count * (f->registers + l->source_count) > 1u << 20) {
    return 0;
  }
  l->registers = f->registers + l->source_count;
  uint32_t length = l->end - l->head, count = l->registers + 1 + length, words = 0;
  for (uint32_t i = 0; i < length; i++) {
    words += f->code[l->head + i].count + 2;
  }
  l->operand = calloc(words, sizeof *l->operand);
  if (!l->operand) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0, at = 0; i < length; i++) {
    const ZxInstruction *op = f->code + l->head + i;
    if (fast_inside(l, l->head + i) && (fast_source(op) || op->op == ZX_OP_METHOD)) {
      l->operand[at + (fast_source(op) ? 1 : 2)] = f->registers + l->first[i] + 1;
    }
    l->first[i] = at;
    at += op->count + 2;
  }
  l->web = malloc(count * sizeof *l->web);
  l->webs = calloc(count, sizeof *l->webs);
  l->entry = calloc((size_t)flow->count * l->registers, sizeof *l->entry);
  l->now = calloc(l->registers, sizeof *l->now);
  l->held = calloc(l->registers, sizeof *l->held);
  l->live = calloc((size_t)length * flow->width, sizeof *l->live);
  l->leave = calloc(length, sizeof *l->leave);
  uint32_t *work = malloc(flow->count * sizeof *work);
  if (!l->web || !l->webs || !l->entry || !l->now || !l->held || !l->live ||
      !l->leave || !work) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < count; i++) {
    l->web[i] = i;
  }
  fast_webs(l, work);
  free(work);
  if (!l->leaf) {
    fast_liveness(l);
  }
  if (!fast_classes(l, count)) {
    return 0;
  }
  if (!l->leaf) {
    fast_keep(l);
    fast_copy_kinds(l);
    l->brief = fast_brief(l);
  }
  return count;
}

/* The ways out at the start of a block: the loop did all its turns, or comes to an
 * operation that needs the runner and tries again later. */
static void fast_exits(FastLoop *l) {
  uint32_t id = l->e->id;
  for (uint32_t b = 0; b < l->flow->count; b++) {
    if (l->in[b] != 2) {
      continue;
    }
    uint32_t to = l->start[b], n = 0;
    fprintf(l->out, "past%u:\n", to);
    fast_store(l, l->entry + (size_t)b * l->registers,
               l->flow->entry + (size_t)b * l->flow->width);
    while (n < l->resumes && l->resume[n] != to) {
      n++;
    }
    if (n == l->resumes) {
      l->resume[l->resumes++] = to;
    }
    if (to > l->head && to < l->end) {
      fprintf(l->out, "  call void @zx_fast_wait(ptr @fast_wait_%u_%u)\n", id, l->head);
    } else {
      fprintf(l->out,
              "  %%again%u = getelementptr i32, ptr @fast_wait_%u_%u, i32 1\n"
              "  store atomic i32 0, ptr %%again%u monotonic, align 4\n",
              to, id, l->head, to);
    }
    fprintf(l->out, "  ret i32 %u\n", n + 1);
  }
}

/* Go to the blocks for a kind of array if all of them have it. */
static void fast_choose(FastLoop *l) {
  for (int i = 0; i < l->copy_count; i++) {
    unsigned char *seen = calloc(l->registers + 1 + l->end - l->head, 1);
    if (!seen) {
      zx_error("out of memory");
    }
    FastText all = fast_text_of("true");
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      const FastWeb *w = fast_inside(l, pc) ? fast_steady(l, pc) : NULL;
      if (w && !seen[w - l->webs]) {
        seen[w - l->webs] = 1;
        FastText kind = fast_emit(l, "load i32, ptr %%kind%u", fast_number(l, w));
        kind = fast_emit(l, "icmp eq i32 %s, %d", kind.s, l->copies[i]);
        all = fast_emit(l, "and i1 %s, %s", all.s, kind.s);
      }
    }
    free(seen);
    fprintf(l->out, "  br i1 %s, label %%b%u.%d, label %%not%d\nnot%d:\n", all.s,
            l->head, l->copies[i], l->copies[i], l->copies[i]);
  }
}

/* Write the variables' start, what is found before the first block, the blocks and
 * the ways out. */
static void fast_parts(FastLoop *l, FastPart parts[4]) {
  for (int i = 0; i < 4; i++) {
    parts[i] = fast_part();
  }
  l->leaves = parts[3].stream;
  l->out = parts[0].stream;
  fast_enter(l);
  l->out = parts[2].stream;
  for (int i = 0; i < l->copy_count; i++) {
    l->kind = l->copies[i];
    fast_blocks(l, parts[1].stream);
  }
  l->kind = 0;
  fast_blocks(l, parts[1].stream);
  l->out = parts[1].stream;
  fast_choose(l);
  l->out = parts[3].stream;
  if (!l->leaf) {
    fast_exits(l);
  }
  for (int i = 0; i < 4; i++) {
    parts[i].text = native_read_stream(parts[i].stream, &parts[i].size);
  }
}

/* Write the fast loop at HEAD to FUNCTIONS and its call to the body, which lets it
 * run before each turn of its own. Mark in COVERED what the loop holds. */
static void fast_loop(Emitter *e, const ForwardedCode *code, const CopyFlow *flow,
                      uint32_t head, FILE *functions, unsigned char *covered) {
  if (!e->calls || !e->calls->program || flow->width > 32) {
    return;
  }
  FastLoop *l = fast_open(e, code, flow, head);
  uint32_t count = fast_body(l) ? fast_find(l) : 0;
  if (count) {
    FastPart parts[4];
    fast_parts(l, parts);
    fast_function(l, functions, parts, count);
    e->uses_dense_slot = 1; /* Its helpers come with that one. */
    for (int i = 0; i < 4; i++) {
      free(parts[i].text);
    }
    fprintf(e->out,
            "  %%fast%u = call i32 @fast_zx_%u_%u(ptr %%ctx, ptr %%regs, ptr "
            "%%homes)\n",
            head, e->id, head);
    if (e->has_borrow) {
      fputs("  store ptr null, ptr %borrow\n", e->out);
    }
    fprintf(e->out, "  switch i32 %%fast%u, label %%slow%u [", head, head);
    for (uint32_t n = 0; n < l->resumes; n++) {
      uint32_t to = l->resume[n];
      fprintf(e->out, "i32 %u, label %%%c%u ", n + 1, flow->label[to] ? 'L' : 'X', to);
      e->resume[to] = 1;
    }
    fprintf(e->out, "]\nslow%u:\n", head);
    for (uint32_t pc = head; pc < l->end; pc++) {
      covered[pc] |= (unsigned char)fast_inside(l, pc);
    }
  }
  fast_dispose(l);
}
