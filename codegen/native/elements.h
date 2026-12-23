/* Direct reads and writes of typed array elements. Only the runtime's view
 * constructor sets fixed_words, for elements whose bytes stay where they are.
 * Their buffer can still be detached between two operations, so every access
 * reads that flag. Everything else goes to the runtime.
 * The aliasing metadata tells LLVM that an element is no part of a view, a heap
 * header or a frame. */
#include "../../../zx/numeric_views.h"

enum { ELEMENT_KINDS = ZX_TA_F64 - ZX_TA_I8 + 1 };

static const char *element_type(int kind) {
  static const char *const types[] = {"i8",  "i8",  "i8",    "i16",   "i16",
                                      "i32", "i32", "float", "double"};
  return types[kind - ZX_TA_I8];
}

/* The bytes and the kind of BASE's elements and the index KEY names. */
static void element_place(FILE *out, const char *name, const char *miss) {
  _Static_assert(offsetof(ZxHeap, fixed_words) == sizeof(void *) + 4 &&
                     offsetof(ZxViewSpan, data) == 0 &&
                     offsetof(ZxViewSpan, detached) == sizeof(void *) &&
                     offsetof(ZxViewSpan, kind) == 2 * sizeof(void *) &&
                     sizeof(int) == 4,
                 "update the LLVM view layout");
  fprintf(out,
          "define internal i1 @%s(ptr %%base, ptr %%key, ptr %%reg, i1 %%unsigned) "
          "alwaysinline {\n"
          "entry:\n"
          "  %%tag = load i32, ptr %%base, !tbaa !10\n"
          "  %%view = icmp eq i32 %%tag, %u\n"
          "  %%ktag = load i32, ptr %%key, !tbaa !10\n"
          "  %%number = icmp eq i32 %%ktag, %u\n"
          "  %%tags = and i1 %%view, %%number\n"
          "  br i1 %%tags, label %%index, label %%miss\n",
          name, ZX_USERDATA, ZX_NUMBER);
  fputs("index:\n"
        "  %hp = getelementptr %Value, ptr %base, i32 0, i32 1\n"
        "  %h = load ptr, ptr %hp, !tbaa !10\n"
        "  %lp = getelementptr %Array, ptr %h, i32 0, i32 3\n"
        "  %len = load i32, ptr %lp, !tbaa !10\n"
        "  %end = uitofp i32 %len to double\n"
        "  %kp = getelementptr %Value, ptr %key, i32 0, i32 1\n"
        "  %x = load double, ptr %kp, !tbaa !10\n"
        "  %lo = fcmp oge double %x, 0.0\n"
        "  %hi = fcmp olt double %x, %end\n"
        "  %range = and i1 %lo, %hi\n"
        "  br i1 %range, label %bounds, label %miss\n"
        "bounds:\n"
        "  %i = fptoui double %x to i32\n"
        "  %roundtrip = uitofp i32 %i to double\n"
        "  %same = fcmp oeq double %roundtrip, %x\n"
        "  %exact = or i1 %unsigned, %same\n"
        "  %dp = getelementptr %Array, ptr %h, i32 0, i32 6\n"
        "  %span = load ptr, ptr %dp, !tbaa !10\n"
        "  %flag = getelementptr ptr, ptr %span, i32 1\n"
        "  %address = load ptr, ptr %flag, !tbaa !10\n"
        "  %detached = load i32, ptr %address, !tbaa !10\n"
        "  %attached = icmp eq i32 %detached, 0\n"
        "  %ok = and i1 %exact, %attached\n"
        "  br i1 %ok, label %access, label %miss\n"
        "access:\n"
        "  %bytes = load ptr, ptr %span, !tbaa !10\n"
        "  %wide = zext i32 %i to i64\n"
        "  %fp = getelementptr ptr, ptr %span, i32 2\n"
        "  %kind = load i32, ptr %fp, !tbaa !10\n"
        "  %payload = getelementptr %Value, ptr %reg, i32 0, i32 1\n",
        out);
  fprintf(out, "  %s\n", miss);
}

static void element_switch(FILE *out) {
  fputs("  switch i32 %kind, label %miss [", out);
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    fprintf(out, "%si32 %d, label %%kind%d", k == ZX_TA_I8 ? "" : " ", k, k);
  }
  fputs("]\n", out);
}

static void element_slot(FILE *out, int kind) {
  fprintf(out, "kind%d:\n  %%slot%d = getelementptr %s, ptr %%bytes, i64 %%wide\n",
          kind, kind, element_type(kind));
}

/* Loads the element at the slot of kind K as the number %nK. */
static void element_number(FILE *out, int k) {
  fprintf(out, "  %%bits%d = load %s, ptr %%slot%d, align 1, !tbaa !12\n", k,
          element_type(k), k);
  if (k == ZX_TA_F64) {
    fprintf(out, "  %%n%d = bitcast double %%bits%d to double\n", k, k);
  } else {
    fprintf(out, "  %%n%d = %s %s %%bits%d to double\n", k,
            k == ZX_TA_F32                                      ? "fpext"
            : k == ZX_TA_I8 || k == ZX_TA_I16 || k == ZX_TA_I32 ? "sitofp"
                                                                : "uitofp",
            element_type(k), k);
  }
}

static void element_read(FILE *out) {
  element_place(out, "zx_read_element", "br label %read\nread:");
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
          "\n  store double %%n, ptr %%payload\n  store i32 %u, ptr %%reg\n"
          "  ret i1 true\nmiss:\n  ret i1 false\n}\n",
          ZX_NUMBER);
}

/* zx_to_uint32 truncates toward zero before wrapping. Numbers out of the range
 * of an i64 take the runtime's way. A clamped byte rounds halves to even, which
 * adding and subtracting 2^52 does. */
static void element_stores(FILE *out) {
  for (int k = ZX_TA_I8; k <= ZX_TA_F64; k++) {
    element_slot(out, k);
    const char *type = element_type(k);
    if (k == ZX_TA_F64) {
      fprintf(out, "  %%x%d = bitcast double %%v to double\n", k);
    } else if (k == ZX_TA_F32) {
      fprintf(out, "  %%x%d = fptrunc double %%v to float\n", k);
    } else if (k == ZX_TA_CLAMPED) {
      fprintf(out,
              "  %%above%d = fcmp ogt double %%v, 0.0\n"
              "  %%floor%d = select i1 %%above%d, double %%v, double 0.0\n"
              "  %%below%d = fcmp olt double %%floor%d, 255.0\n"
              "  %%fit%d = select i1 %%below%d, double %%floor%d, double 255.0\n"
              "  %%near%d = fadd double %%fit%d, 0x4330000000000000\n"
              "  %%whole%d = fsub double %%near%d, 0x4330000000000000\n"
              "  %%x%d = fptoui double %%whole%d to i8\n",
              k, k, k, k, k, k, k, k, k, k, k, k, k, k);
    } else {
      fprintf(out,
              "  %%min%d = fcmp oge double %%v, 0xC3E0000000000000\n"
              "  %%max%d = fcmp olt double %%v, 0x43E0000000000000\n"
              "  %%fits%d = and i1 %%min%d, %%max%d\n"
              "  br i1 %%fits%d, label %%put%d, label %%miss\nput%d:\n"
              "  %%long%d = fptosi double %%v to i64\n"
              "  %%x%d = trunc i64 %%long%d to %s\n",
              k, k, k, k, k, k, k, k, k, k, k, type);
    }
    fprintf(out, "  store %s %%x%d, ptr %%slot%d, align 1, !tbaa !12\n  ret i1 true\n",
            type, k, k);
  }
}

static void element_write(FILE *out) {
  element_place(out, "zx_write_element", "%type = load i32, ptr %reg");
  fprintf(out,
          "  %%numeric = icmp eq i32 %%type, %u\n"
          "  br i1 %%numeric, label %%write, label %%miss\nwrite:\n"
          "  %%v = load double, ptr %%payload\n",
          ZX_NUMBER);
  element_switch(out);
  element_stores(out);
  fputs("miss:\n  ret i1 false\n}\n", out);
}

static void fixed_elements(FILE *out) {
  element_read(out);
  element_write(out);
}
