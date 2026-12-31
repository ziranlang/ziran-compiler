/* Writes a MachineUnit as C for GCC and Clang, see machine_c.h.
 *
 * Symbol N is yN, its real name comes from an __asm__ label. Register N is rN, unsigned
 * for integers, stack object N is oN and label N is LN. */
#include "machine_c.h"
#include <stdlib.h>
#include <string.h>

static const char prelude[] = "typedef unsigned char u8;\n"
                              "typedef signed char s8;\n"
                              "typedef unsigned short u16;\n"
                              "typedef short s16;\n"
                              "typedef unsigned u32;\n"
                              "typedef int s32;\n"
                              "typedef unsigned long u64;\n"
                              "typedef long s64;\n"
                              "typedef float f32;\n"
                              "typedef double f64;\n"
                              "#define MEMORY(type) typedef type type##_at "
                              "__attribute__((may_alias, aligned(1)))\n"
                              "MEMORY(u8);\nMEMORY(s8);\nMEMORY(u16);\nMEMORY(s16);\n"
                              "MEMORY(u32);\nMEMORY(u64);\nMEMORY(f32);\nMEMORY(f64);\n"
                              "/* Hides where a pointer comes from, so that GCC takes "
                              "the call as it is written. */\n"
                              "static inline void *hidden(const void *p) { "
                              "__asm__(\"\" : \"+r\"(p)); return (void *)p; }\n"
                              "static inline u32 rotate_32(u32 x, u32 n) { "
                              "return x << (n & 31) | x >> (-n & 31); }\n"
                              "static inline u64 rotate_64(u64 x, u32 n) { "
                              "return x << (n & 63) | x >> (-n & 63); }\n";

static const char vectors[] =
    "#include <immintrin.h>\n"
    "typedef __m128i v128;\n"
    "typedef __m128i_u v128_at;\n"
    "#define FLOATS(f, a, b) "
    "_mm_castps_si128(f(_mm_castsi128_ps(a), _mm_castsi128_ps(b)))\n"
    "#define DOUBLES(f, a, b) "
    "_mm_castpd_si128(f(_mm_castsi128_pd(a), _mm_castsi128_pd(b)))\n"
    "typedef struct __attribute__((packed, may_alias)) { __m128i v; } v128_volatile;\n";

static const char *const types[MT_TYPES] = {"void", "u32", "u64", "f32", "f64", "v128"};
static const char *const signed_types[MT_TYPES] = {"void", "s32", "s64",
                                                   "f32",  "f64", "v128"};

typedef struct {
  FILE *out;
  const MachineUnit *u;
  const MachineFunction *f;
  int twice; /* whether the function calls something like setjmp */
} Writer;

static int has_vectors(const MachineUnit *u) {
  for (size_t i = 0; i < u->function_count; i++) {
    const MachineFunction *f = u->functions[i];
    for (uint32_t k = 0; k < f->register_count; k++) {
      if (f->types[k] == MT_V128) {
        return 1;
      }
    }
  }
  return 0;
}

/* ---------- structs that are passed as values ---------- */

static void struct_name(FILE *out, const MachineValue *v) {
  fprintf(out, "z%u_%u_%u%u", v->size, v->alignment, v->halves[0], v->halves[1]);
}

static void define_half(FILE *out, unsigned class, unsigned number, uint32_t size) {
  if (class == MP_FLOAT && (size == 4 || size == 8)) {
    fprintf(out, " f%u h%u;", size * 8, number);

  } else if (class == MP_INTEGER && size == 8) {
    fprintf(out, " u64 h%u;", number);

  } else if (class == MP_INTEGER) {

    fprintf(out, " u8 h%u[%u];", number, size);
  } else {

    fprintf(out, "\n#error a struct with a half of %u bytes and class %u\n", size,
            class);
  }
}

/* A struct that a C compiler passes as V says. */
static void define_struct(FILE *out, const MachineValue *v) {
  fprintf(out,
          "#ifndef Z%u_%u_%u%u\n#define Z%u_%u_%u%u\ntypedef struct "
          "__attribute__((packed, may_alias, aligned(%u))) {",
          v->size, v->alignment, v->halves[0], v->halves[1], v->size, v->alignment,
          v->halves[0], v->halves[1], v->alignment ? v->alignment : 1);
  if (v->halves[0] != MP_MEMORY) {
    define_half(out, v->halves[0], 0, v->size > 8 ? 8 : v->size);
    if (v->size > 8) {
      define_half(out, v->halves[1], 1, v->size - 8);
    }
  } else if (v->size > 16) {
    fprintf(out, " u8 b[%u];", v->size);
  } else if (v->size > 2) {
    /* A field out of place puts a small struct in memory. */
    fprintf(out, " u8 a; u16 b; u8 c[%u];", v->size - 3);
  } else {
    fprintf(out, "\n#error a struct of %u bytes in memory\n", v->size);
  }
  fprintf(out, " } ");
  struct_name(out, v);
  fprintf(out, ";\n#endif\n");
}

static int is_struct(const MachineValue *v) {
  return !v->type && v->size;
}

static void define_structs(FILE *out, const MachineFunction *f) {
  if (is_struct(&f->result)) {
    define_struct(out, &f->result);
  }
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    if (is_struct(&f->parameters[k])) {
      define_struct(out, &f->parameters[k]);
    }
  }
  for (size_t i = 0; i < f->call_count; i++) {
    if (is_struct(&f->calls[i].result)) {
      define_struct(out, &f->calls[i].result);
    }
  }
  for (size_t i = 0; i < f->argument_count; i++) {
    if (is_struct(&f->arguments[i])) {
      define_struct(out, &f->arguments[i]);
    }
  }
}

static void value_type(FILE *out, const MachineValue *v) {
  if (is_struct(v)) {
    struct_name(out, v);
  } else {
    fprintf(out, "%s", types[v->type]);
  }
}

/* ---------- symbols ---------- */

static void escaped(FILE *out, const unsigned char *bytes, uint64_t size) {
  for (uint64_t i = 0; i < size; i += 32) {
    fprintf(out, "\n  \"");
    for (uint64_t k = i; k < size && k < i + 32; k++) {
      fprintf(out, "\\%03o", bytes[k]);
    }
    fprintf(out, "\"");
  }
}

static int compare_addresses(const void *left, const void *right) {
  const MachineAddress *a = left, *b = right;
  return (a->offset > b->offset) - (a->offset < b->offset);
}

static int has_bytes(const MachineSymbol *s) {
  return s->place == MD_CONST || s->place == MD_DATA || s->place == MD_TLS_DATA;
}

/* The pointers of S in the order of their places, as the reader need not sort them. */
static MachineAddress *sorted_addresses(const MachineUnit *u, const MachineSymbol *s) {
  MachineAddress *sorted = calloc((size_t)s->address_count + 1, sizeof *sorted);
  if (!sorted) {
    abort();
  }
  if (s->address_count) {
    memcpy(sorted, u->addresses + s->first_address, s->address_count * sizeof *sorted);
  }
  qsort(sorted, s->address_count, sizeof *sorted, compare_addresses);
  return sorted;
}

static void define_data_type(FILE *out, const MachineUnit *u, uint32_t index) {
  const MachineSymbol *s = u->symbols + index;
  MachineAddress *addresses = sorted_addresses(u, s);
  uint64_t at = 0;
  fprintf(out, "struct d%u {", index);
  for (uint32_t k = 0; k <= s->address_count; k++) {
    uint64_t next = k < s->address_count ? addresses[k].offset : s->size;
    if (next > at || !s->address_count) {
      fprintf(out, " u8 b%u[%llu];", k, (unsigned long long)(next - at));
    }
    if (k < s->address_count) {
      fprintf(out, " void *p%u;", k);
      at = next + 8;
    }
  }
  fprintf(out, " } __attribute__((packed, aligned(%u)));\n",
          s->alignment ? s->alignment : 1);
  free(addresses);
}

static void declare(FILE *out, const MachineUnit *u, uint32_t index) {
  const MachineSymbol *s = u->symbols + index;
  if (s->is_thread_local || s->place == MD_TLS_DATA || s->place == MD_TLS_ZERO) {
    fprintf(out, "_Thread_local ");
  }
  if (s->place == MD_CONST) {
    fprintf(out, "const ");
  }
  if (has_bytes(s)) {
    fprintf(out, "struct d%u y%u", index, index);
  } else if (s->place == MD_UNDEFINED) {
    fprintf(out, "u8 y%u[]", index);
  } else {
    fprintf(out, "u8 y%u[%llu]", index, (unsigned long long)s->size);
  }
}

static void attributes(FILE *out, const MachineSymbol *s) {
  if (s->name && (s->binding != MB_LOCAL || s->place == MD_UNDEFINED)) {
    fprintf(out, " __asm__(\"%s\")", s->name);
  }
  if (s->binding == MB_WEAK) {
    fprintf(out, " __attribute__((weak))");
  }
  if (s->hidden) {
    fprintf(out, " __attribute__((visibility(\"hidden\")))");
  }
}

static void initialize(FILE *out, const MachineUnit *u, uint32_t index) {
  const MachineSymbol *s = u->symbols + index;
  MachineAddress *addresses = sorted_addresses(u, s);
  uint64_t at = 0;
  fprintf(out, " = {");
  for (uint32_t k = 0; k <= s->address_count; k++) {
    uint64_t next = k < s->address_count ? addresses[k].offset : s->size;
    if (next > at) {
      fprintf(out, "%s", k ? ", " : "");
      escaped(out, s->bytes + at, next - at);
    }
    if (k < s->address_count) {
      fprintf(out, "%s(char *)&y%u + %lldL", next > at || k ? ", " : "",
              addresses[k].symbol, (long long)addresses[k].addend);
      at = next + 8;
    }
  }
  fprintf(out, "}");
  free(addresses);
}

/* ---------- functions ---------- */

static void signature(FILE *out, const MachineFunction *f, uint32_t index) {
  value_type(out, &f->result);
  fprintf(out, " y%u(", index);
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    fprintf(out, "%s", k ? ", " : "");
    value_type(out, f->parameters + k);
    fprintf(out, " p%u", k);
  }
  fprintf(out, "%s)", f->variadic ? ", ..." : f->parameter_count ? "" : "void");
}

static int same_value(const MachineValue *a, const MachineValue *b) {
  return a->type == b->type &&
         (a->type ||
          (a->size == b->size && (!a->size || (a->alignment == b->alignment &&
                                               !memcmp(a->halves, b->halves, 2)))));
}

/* The function that OP calls, if it is defined here with just these types. */
static const MachineFunction *known(const Writer *w, const MachineOp *op) {
  const MachineCall *call = w->f->calls + op->b;
  const MachineSymbol *s = w->u->symbols + op->a;
  if (op->op != MO_CALL || s->place != MD_CODE) {
    return NULL;
  }
  const MachineFunction *f = w->u->functions[s->function];
  if (f->parameter_count != (call->variadic ? call->fixed : call->count) ||
      !f->variadic != !call->variadic || !same_value(&f->result, &call->result)) {
    return NULL;
  }
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    if (!same_value(f->parameters + k, w->f->arguments + call->arguments + k)) {
      return NULL;
    }
  }
  return f;
}

static void call_types(FILE *out, const MachineFunction *f, const MachineCall *call) {
  uint32_t named = call->variadic ? call->fixed : call->count;
  fprintf(out, "(");
  for (uint32_t k = 0; k < named; k++) {
    fprintf(out, "%s", k ? ", " : "");
    value_type(out, f->arguments + call->arguments + k);
  }
  fprintf(out, "%s)", call->variadic ? named ? ", ..." : "" : named ? "" : "void");
}

/* setjmp and the like must be called by name, with the type of its first call. */
static void declare_twice(FILE *out, const MachineUnit *u) {
  char *done = calloc(u->symbol_count + 1, 1);
  if (!done) {
    abort();
  }
  for (size_t i = 0; i < u->function_count; i++) {
    const MachineFunction *f = u->functions[i];
    for (size_t k = 0; k < f->count; k++) {
      const MachineOp *op = f->code + k;
      if (op->op == MO_CALL && f->calls[op->b].twice && !done[op->a]) {
        const MachineCall *call = f->calls + op->b;
        done[op->a] = 1;
        value_type(out, &call->result);
        fprintf(out, " t%u", op->a);
        call_types(out, f, call);
        fprintf(out, " __asm__(\"%s\") __attribute__((returns_twice));\n",
                u->symbols[op->a].name);
      }
    }
  }
  free(done);
}

static void integer(FILE *out, int64_t value) {
  if (value > -100000 && value < 100000) {
    fprintf(out, "%lldL", (long long)value);
  } else {
    fprintf(out, "0x%llxUL", (unsigned long long)value);
  }
}

/* The memory of OP: *(TYPE *)(rA + value) */
static void memory(const Writer *w, const MachineOp *op, const char *type) {
  fprintf(w->out, "*(%s%s_at *)(r%u + ", op->is_volatile ? "volatile " : "", type,
          op->a);
  integer(w->out, op->value);
  fprintf(w->out, ")");
}

static void vector_memory(const Writer *w, const MachineOp *op) {
  if (op->is_volatile) {
    fprintf(w->out, "((volatile v128_volatile *)(r%u + ", op->a);
    integer(w->out, op->value);
    fprintf(w->out, "))->v");
  } else {
    fprintf(w->out, "*(v128_at *)(r%u + ", op->a);
    integer(w->out, op->value);
    fprintf(w->out, ")");
  }
}

static void write_call(const Writer *w, const MachineOp *op) {
  FILE *out = w->out;
  const MachineFunction *f = w->f;
  const MachineCall *call = f->calls + op->b;
  if (is_struct(&call->result)) {
    fprintf(out, "*(");
    struct_name(out, &call->result);
    fprintf(out, " *)r%u = ", call->result.reg);
  } else if (op->to != MACHINE_NONE && call->result.type) {
    static const char *const narrow[ML_KINDS] = {
        [ML_U8] = "(u8)", [ML_S8] = "(s8)", [ML_U16] = "(u16)", [ML_S16] = "(s16)"};
    const char *cast = call->result.narrow & MACHINE_NARROW
                           ? narrow[call->result.narrow & ~MACHINE_NARROW]
                           : NULL;
    fprintf(out, "r%u = %s", op->to, cast ? cast : "");
  }
  if (call->twice && op->op == MO_CALL) {
    fprintf(out, "t%u", op->a);
  } else if (known(w, op)) {
    fprintf(out, "y%u", op->a);
  } else {
    fprintf(out, "((");
    value_type(out, &call->result);
    fprintf(out, " (*)");
    call_types(out, f, call);
    fprintf(out, op->op == MO_CALL ? ")hidden(&y%u))" : ")r%u)", op->a);
  }
  fprintf(out, "(");
  for (uint32_t k = 0; k < call->count; k++) {
    const MachineValue *v = f->arguments + call->arguments + k;
    fprintf(out, "%s", k ? ", " : "");
    if (is_struct(v)) {
      fprintf(out, "*(");
      struct_name(out, v);
      fprintf(out, " *)");
    }
    fprintf(out, "r%u", v->reg);
  }
  fprintf(out, ");\n");
}

static void write_convert(const Writer *w, const MachineOp *op) {
  FILE *out = w->out;
  const char *to = types[op->result];
  switch (op->kind) {
  case MV_SIGN:
  case MV_SIGNED:
    fprintf(out, "(%s)(%s)r%u;\n", to, signed_types[op->type], op->a);
    break;
  case MV_ZERO:
  case MV_WRAP:
  case MV_UNSIGNED:
  case MV_TO_UNSIGNED:
  case MV_FLOAT:
    fprintf(out, "(%s)r%u;\n", to, op->a);
    break;
  case MV_S8:
  case MV_S16:
  case MV_S32:
    fprintf(out, "(%s)(%s)r%u;\n", to,
            op->kind == MV_S8    ? "s8"
            : op->kind == MV_S16 ? "s16"
                                 : "s32",
            op->a);
    break;
  case MV_TO_SIGNED:
    fprintf(out, "(%s)(%s)r%u;\n", to, signed_types[op->result], op->a);
    break;
  case MV_BITS:
    fprintf(out, "((union { %s from; %s to; }){r%u}).to;\n", types[op->type], to,
            op->a);
    break;
  default:
    fprintf(out, "\n#error conversion %u\n", op->kind);
  }
}

static void write_vector(const Writer *w, const MachineOp *op) {
  static const char *const calls[MX_KINDS] = {
      [MX_SET1_8] = "_mm_set1_epi8((char)r%u)",
      [MX_SET1_32] = "_mm_set1_epi32((s32)r%u)",
      [MX_ZERO] = "_mm_setzero_si128()",
      [MX_EQUAL_8] = "_mm_cmpeq_epi8(r%u, r%u)",
      [MX_OR] = "_mm_or_si128(r%u, r%u)",
      [MX_AND] = "_mm_and_si128(r%u, r%u)",
      [MX_XOR] = "_mm_xor_si128(r%u, r%u)",
      [MX_ADD_32] = "_mm_add_epi32(r%u, r%u)",
      [MX_ADD_64] = "_mm_add_epi64(r%u, r%u)",
      [MX_MASK_8] = "(u32)_mm_movemask_epi8(r%u)",
      [MX_SHUFFLE_32] = "_mm_shuffle_epi32(r%u, %u)",
      [MX_SHUFFLE_8] = "_mm_shuffle_epi8(r%u, r%u)",
      [MX_ALIGN_8] = "_mm_alignr_epi8(r%u, r%u, %u)",
      [MX_LOW_64] = "_mm_unpacklo_epi64(r%u, r%u)",
      [MX_HIGH_64] = "_mm_unpackhi_epi64(r%u, r%u)",
      [MX_SHA_ROUNDS] = "_mm_sha256rnds2_epu32(r%u, r%u, r%u)",
      [MX_SHA_WORDS1] = "_mm_sha256msg1_epu32(r%u, r%u)",
      [MX_SHA_WORDS2] = "_mm_sha256msg2_epu32(r%u, r%u)",
      [MX_ADD_F32] = "FLOATS(_mm_add_ps, r%u, r%u)",
      [MX_SUB_F32] = "FLOATS(_mm_sub_ps, r%u, r%u)",
      [MX_MUL_F32] = "FLOATS(_mm_mul_ps, r%u, r%u)",
      [MX_DIV_F32] = "FLOATS(_mm_div_ps, r%u, r%u)",
      [MX_ADD_F64] = "DOUBLES(_mm_add_pd, r%u, r%u)",
      [MX_SUB_F64] = "DOUBLES(_mm_sub_pd, r%u, r%u)",
      [MX_MUL_F64] = "DOUBLES(_mm_mul_pd, r%u, r%u)",
      [MX_DIV_F64] = "DOUBLES(_mm_div_pd, r%u, r%u)",
      [MX_SUB_32] = "_mm_sub_epi32(r%u, r%u)",
      [MX_SUB_64] = "_mm_sub_epi64(r%u, r%u)",
      [MX_SET1_F32] = "_mm_castps_si128(_mm_set1_ps(r%u))",
      [MX_SET1_F64] = "_mm_castpd_si128(_mm_set1_pd(r%u))",
      [MX_SET1_64] = "_mm_set1_epi64x((s64)r%u)",
      [MX_ADD_8] = "_mm_add_epi8(r%u, r%u)",
      [MX_SUB_8] = "_mm_sub_epi8(r%u, r%u)",
      [MX_GREATER_8] = "_mm_cmpgt_epi8(r%u, r%u)",
      [MX_DISTANCE_8] = "_mm_sad_epu8(r%u, r%u)",
      [MX_FIRST_32] = "(u32)_mm_cvtsi128_si32(r%u)",
      [MX_FIRST_F32] = "_mm_cvtss_f32(_mm_castsi128_ps(r%u))",
      [MX_FIRST_F64] = "_mm_cvtsd_f64(_mm_castsi128_pd(r%u))",
      [MX_PAIR_F64] = "_mm_castpd_si128(_mm_setr_pd(r%u, r%u))",
      [MX_SQRT_F64] = "_mm_castpd_si128(_mm_sqrt_pd(_mm_castsi128_pd(r%u)))",
      [MX_HIGH_F64] = "DOUBLES(_mm_unpackhi_pd, r%u, r%u)"};
  if (op->kind == MX_COMPARE_F64) {
    static const char *const how[8] = {"eq",  "lt",  "le",  "unord",
                                       "neq", "nlt", "nle", "ord"};
    fprintf(w->out, "DOUBLES(_mm_cmp%s_pd, r%u, r%u);\n", how[op->value & 7], op->a,
            op->b);
    return;
  }
  if (op->kind >= MX_KINDS || !calls[op->kind]) {
    fprintf(w->out, "\n#error vector operation %u\n", op->kind);
    return;
  }
  uint32_t second = op->kind == MX_SHUFFLE_32 ? (uint32_t)op->value & 255 : op->b;
  uint32_t third = op->kind == MX_ALIGN_8 ? (uint32_t)op->value & 255 : op->c;
  fprintf(w->out, calls[op->kind], op->a, second, third);
  fprintf(w->out, ";\n");
}

static void write_atomic(const Writer *w, const MachineOp *op) {
  static const char *const calls[MA_KINDS] = {
      [MA_LOAD] = "load_n",   [MA_STORE] = "store_n", [MA_EXCHANGE] = "exchange_n",
      [MA_ADD] = "fetch_add", [MA_SUB] = "fetch_sub", [MA_AND] = "fetch_and",
      [MA_OR] = "fetch_or",   [MA_XOR] = "fetch_xor"};
  FILE *out = w->out;
  const char *type = op->size == 1   ? "u8"
                     : op->size == 2 ? "u16"
                     : op->size == 4 ? "u32"
                                     : "u64";
  fprintf(out, "{ %s *at = (%s *)(r%u + ", type, type, op->a);
  integer(out, op->value);
  fprintf(out, "); ");
  if (op->kind == MA_COMPARE) {
    fprintf(
        out,
        "%s was = (%s)r%u; __atomic_compare_exchange_n(at, &was, (%s)r%u, 0, 5, 5); ",
        type, type, op->c, type, op->b);
    if (op->to != MACHINE_NONE) {
      fprintf(out, "r%u = was; ", op->to);
    }
    fprintf(out, "}\n");
    return;
  }
  if (op->to != MACHINE_NONE && op->kind != MA_STORE) {
    fprintf(out, "r%u = ", op->to);
  }
  fprintf(out, "__atomic_%s(at, ", calls[op->kind]);
  if (op->kind != MA_LOAD) {
    fprintf(out, "(%s)r%u, ", type, op->b);
  }
  fprintf(out, "5); }\n");
}

static void write_switch(const Writer *w, const MachineOp *op) {
  const MachineSwitch *s = w->f->switches + op->b;
  const char *type = signed_types[w->f->types[op->a]];
  fprintf(w->out, "switch ((%s)r%u) {", type, op->a);
  for (uint32_t k = 0; k < s->count; k++) {
    const MachineCase *c = w->f->cases + s->first + k;
    fprintf(w->out, " case (%s)", type);
    integer(w->out, c->value);
    fprintf(w->out, ": goto L%u;", c->label);
  }
  fprintf(w->out, " default: goto L%u; }\n", s->other);
}

static void write_overflow(const Writer *w, const MachineOp *op) {
  static const char *const names[] = {"add", "sub", "mul"};
  const char *type = op->kind >= MF_UADD ? types[op->type] : signed_types[op->type];
  fprintf(w->out,
          "{ %s wrapped; u32 over = __builtin_%s_overflow((%s)r%u, (%s)r%u, &wrapped); "
          "r%u = (%s)wrapped; r%u = over; }\n",
          type, names[op->kind % 3], type, op->a, type, op->b, op->to, types[op->type],
          op->c);
}

static void write_constant(const Writer *w, const MachineOp *op) {
  unsigned long long bits = (unsigned long long)op->value;
  if (op->type == MT_F32) {
    fprintf(w->out, "((union { u32 from; f32 to; }){0x%llxu}).to;\n",
            bits & 0xffffffff);
  } else if (op->type == MT_F64) {
    fprintf(w->out, "((union { u64 from; f64 to; }){0x%llxUL}).to;\n", bits);
  } else {
    fprintf(w->out, "(%s)", types[op->type]);
    integer(w->out, op->value);
    fprintf(w->out, ";\n");
  }
}

/* An operation of the form rTO = VALUE. Returns 0 for the other ones. */
static int write_value(const Writer *w, const MachineOp *op) {
  static const char *const binary[MO_OPERATIONS] = {
      [MO_ADD] = "+",  [MO_SUB] = "-",  [MO_MUL] = "*", [MO_DIV] = "/", [MO_UDIV] = "/",
      [MO_REM] = "%",  [MO_UREM] = "%", [MO_AND] = "&", [MO_OR] = "|",  [MO_XOR] = "^",
      [MO_SHL] = "<<", [MO_SHR] = ">>", [MO_SAR] = ">>"};
  static const char *const compared[MC_KINDS] = {"==", "!=", "<",  "<=", ">",
                                                 ">=", "<",  "<=", ">",  ">="};
  static const char *const loaded[ML_KINDS] = {"u8",  "s8",  "u16", "s16", "u32",
                                               "u64", "f32", "f64", "v128"};
  FILE *out = w->out;
  const char *type = types[op->type], *with_sign = signed_types[op->type];
  int wide = op->type == MT_I64 || op->type == MT_F64;
  switch (op->op) {
  case MO_CONST:
    fprintf(out, "r%u = ", op->to);
    write_constant(w, op);
    break;
  case MO_COPY:
    fprintf(out, "r%u = r%u;\n", op->to, op->a);
    break;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_UDIV:
  case MO_UREM:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
    fprintf(out, "r%u = r%u %s r%u;\n", op->to, op->a, binary[op->op], op->b);
    break;
  case MO_DIV:
  case MO_REM:
    fprintf(out, "r%u = (%s)((%s)r%u %s (%s)r%u);\n", op->to, type, with_sign, op->a,
            binary[op->op], with_sign, op->b);
    break;
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
    fprintf(out, "r%u = (%s)((%s)r%u %s (r%u & %u));\n", op->to, type,
            op->op == MO_SAR ? with_sign : type, op->a, binary[op->op], op->b,
            wide ? 63 : 31);
    break;
  case MO_ROTL:
    fprintf(out, "r%u = rotate_%s(r%u, r%u);\n", op->to, wide ? "64" : "32", op->a,
            op->b);
    break;
  case MO_NEG:
    fprintf(out, "r%u = -r%u;\n", op->to, op->a);
    break;
  case MO_NOT:
    fprintf(out, "r%u = ~r%u;\n", op->to, op->a);
    break;
  case MO_COMPARE: {
    const char *as = op->kind >= MC_ULT ? type : with_sign;
    fprintf(out, "r%u = (%s)r%u %s (%s)r%u;\n", op->to, as, op->a, compared[op->kind],
            as, op->b);
    break;
  }
  case MO_CONVERT:
    fprintf(out, "r%u = ", op->to);
    write_convert(w, op);
    break;
  case MO_SELECT:
    fprintf(out, "r%u = r%u ? r%u : r%u;\n", op->to, op->a, op->b, op->c);
    break;
  case MO_SQRT:
    fprintf(out, "r%u = __builtin_sqrt%s(r%u);\n", op->to, wide ? "" : "f", op->a);
    break;
  case MO_ABS:
    fprintf(out, "r%u = __builtin_fabs%s(r%u);\n", op->to, wide ? "" : "f", op->a);
    break;
  case MO_COPYSIGN:
    fprintf(out, "r%u = __builtin_copysign%s(r%u, r%u);\n", op->to, wide ? "" : "f",
            op->a, op->b);
    break;
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
    fprintf(out, "r%u = (u32)__builtin_%s%s(r%u);\n", op->to,
            op->op == MO_CLZ   ? "clz"
            : op->op == MO_CTZ ? "ctz"
                               : "popcount",
            wide ? "l" : "", op->a);
    break;
  case MO_BSWAP:
    fprintf(out, "r%u = __builtin_bswap%u(r%u);\n", op->to, op->kind * 8, op->a);
    break;
  case MO_HIGH:
  case MO_UHIGH:
    fprintf(out, "r%u = (%s)(((%s__int128)(%s)r%u * (%s)r%u) >> %u);\n", op->to, type,
            op->op == MO_HIGH ? "" : "unsigned ", op->op == MO_HIGH ? with_sign : type,
            op->a, op->op == MO_HIGH ? with_sign : type, op->b, wide ? 64 : 32);
    break;
  case MO_SYMBOL:
    fprintf(out, "r%u = (u64)&y%u + ", op->to, op->a);
    integer(out, op->value);
    fprintf(out, ";\n");
    break;
  case MO_STACK:
    /* With setjmp, C keeps only what others can reach. */
    fprintf(out, w->twice ? "r%u = (u64)hidden(o%u) + " : "r%u = (u64)o%u + ", op->to,
            op->a);
    integer(out, op->value);
    fprintf(out, ";\n");
    break;
  case MO_LOAD:
    fprintf(out, "r%u = ", op->to);
    if (op->kind == ML_V128) {
      vector_memory(w, op);
    } else {
      memory(w, op, loaded[op->kind]);
    }
    fprintf(out, ";\n");
    break;
  case MO_FRAME_ADDRESS:
    fprintf(out, "r%u = (u64)__builtin_frame_address(0);\n", op->to);
    break;
  case MO_VECTOR:
    fprintf(out, "r%u = ", op->to);
    write_vector(w, op);
    break;
  default:
    return 0;
  }
  return 1;
}

static void write_operation(const Writer *w, const MachineOp *op) {
  static const char *const stored[MS_KINDS] = {"u8",  "u16", "u32", "u64",
                                               "f32", "f64", "v128"};
  FILE *out = w->out;
  const MachineFunction *f = w->f;
  fprintf(out, "  ");
  if (write_value(w, op)) {
    return;
  }
  switch (op->op) {
  case MO_NOTHING:
    fprintf(out, ";\n");
    break;
  case MO_OVERFLOW:
    write_overflow(w, op);
    break;
  case MO_STORE:
    if (op->kind == MS_V128) {
      vector_memory(w, op);
    } else {
      memory(w, op, stored[op->kind]);
    }
    fprintf(out, " = r%u;\n", op->b);
    break;
  case MO_MOVE:
    fprintf(out, "__builtin_memmove((void *)r%u, (void *)r%u, %lluUL);\n", op->a, op->b,
            (unsigned long long)op->value);
    break;
  case MO_FILL:
    fprintf(out, "__builtin_memset((void *)r%u, %u, %lluUL);\n", op->a, op->kind,
            (unsigned long long)op->value);
    break;
  case MO_ATOMIC:
    write_atomic(w, op);
    break;
  case MO_FENCE:
    fprintf(out,
            op->kind ? "__atomic_signal_fence(5);\n" : "__atomic_thread_fence(5);\n");
    break;
  case MO_PAUSE:
    fprintf(out, "__builtin_ia32_pause();\n");
    break;
  case MO_JUMP:
    fprintf(out, "goto L%u;\n", op->a);
    break;
  case MO_BRANCH:
    fprintf(out, "if (r%u) goto L%u; else goto L%u;\n", op->a, op->b, op->c);
    break;
  case MO_SWITCH:
    write_switch(w, op);
    break;
  case MO_CALL:
  case MO_CALL_VALUE:
    write_call(w, op);
    if (f->calls[op->b].never) {
      fprintf(out, "  __builtin_unreachable();\n");
    }
    break;
  case MO_RETURN:
    fprintf(out, "return");
    if (op->a != MACHINE_NONE && is_struct(&f->result)) {
      fprintf(out, " *(");
      struct_name(out, &f->result);
      fprintf(out, " *)r%u", op->a);
    } else if (op->a != MACHINE_NONE) {
      fprintf(out, " r%u", op->a);
    }
    fprintf(out, ";\n");
    break;
  case MO_UNREACHABLE:
    fprintf(out, "__builtin_unreachable();\n");
    break;
  case MO_TRAP:
    fprintf(out, "__builtin_trap();\n");
    break;
  case MO_SAVED_REGISTERS: {
    static const char *const saved[] = {"rbx", "rbp", "r12", "r13", "r14", "r15"};
    for (int k = 0; k < 6; k++) {
      fprintf(
          out,
          "%s__asm__ volatile(\"movq %%%%%s, %%0\" : \"=m\"(((u64_at *)r%u)[%d]));\n",
          k ? "  " : "", saved[k], op->a, k);
    }
    break;
  }
  case MO_ALLOCATE:
    /* 16 bytes below each allocation hold the stack pointer that belongs to it. */
    if (op->b == MACHINE_NONE) {
      fprintf(out, "stack_restore(stack);\n");
    } else {
      fprintf(out, "stack_restore(*(void **)(r%u - 16));\n", op->b);
    }
    fprintf(out, "  r%u = (u64)__builtin_alloca_with_align(r%u + 16, 128) + 16;\n",
            op->to, op->a);
    fprintf(out, "  *(void **)(r%u - 16) = stack_save();\n", op->to);
    break;
  case MO_VA_START:
    fprintf(out, "__builtin_va_start(*(__builtin_va_list *)r%u, p%u);\n", op->a,
            f->parameter_count - 1);
    break;
  default:
    fprintf(out, "\n#error operation %u\n", op->op);
  }
}

/* The processor features that the vector operations of F need beyond SSE2. */
static int needs_more_vectors(const MachineFunction *f) {
  for (size_t i = 0; i < f->count; i++) {
    unsigned kind = f->code[i].kind;
    if (f->code[i].op == MO_VECTOR &&
        (kind == MX_SHUFFLE_8 || kind == MX_ALIGN_8 ||
         (kind >= MX_SHA_ROUNDS && kind <= MX_SHA_WORDS2))) {
      return 1;
    }
  }
  return 0;
}

/* Clang lacks the functions that GCC has for this. With an array of variable length in
 * the function, both reach everything else without the stack pointer. Naming it as an
 * operand keeps Clang from doing this before the function has set up its frame. */
static const char stack_pointer[] =
    "#ifdef __clang__\n"
    "register unsigned long stack_pointer __asm__(\"rsp\");\n"
    "#define stack_save() ({ void *at; __asm__ volatile(\"mov %%rsp, %0\" : "
    "\"=r\"(at), \"+r\"(stack_pointer)); at; })\n"
    "#define stack_restore(at) __asm__ volatile(\"mov %1, %%rsp\" : "
    "\"+r\"(stack_pointer) : \"r\"(at) : \"memory\")\n"
    "#else\n"
    "#define stack_save() __builtin_stack_save()\n"
    "#define stack_restore(at) __builtin_stack_restore(at)\n"
    "#endif\n";

static int has_operation(const MachineFunction *f, unsigned op) {
  for (size_t i = 0; i < f->count; i++) {
    if (f->code[i].op == op) {
      return 1;
    }
  }
  return 0;
}

static int calls_twice(const MachineFunction *f) {
  for (size_t i = 0; i < f->call_count; i++) {
    if (f->calls[i].twice) {
      return 1;
    }
  }
  return 0;
}

static void function_head(FILE *out, const MachineUnit *u, const MachineFunction *f) {
  const MachineSymbol *s = u->symbols + f->symbol;
  fprintf(out, "%s%s", s->binding == MB_LOCAL ? "static " : "",
          f->never_inline ? "__attribute__((noinline)) " : "");
  if (needs_more_vectors(f)) {
    fprintf(out, "__attribute__((target(\"sha,ssse3\"))) ");
  }
  signature(out, f, f->symbol);
}

static int compare_labels(const void *left, const void *right) {
  const uint32_t *a = left, *b = right;
  return (a[0] > b[0]) - (a[0] < b[0]);
}

static void write_function(FILE *out, const MachineUnit *u, const MachineFunction *f) {
  Writer w = {out, u, f, calls_twice(f)};
  uint32_t(*labels)[2] = calloc(f->label_count + 1, sizeof *labels);
  size_t label = 0;
  if (!labels) {
    abort();
  }
  fprintf(out, "\n");
  if (has_operation(f, MO_SWITCH_STACK)) {
    fprintf(out, "__attribute__((naked)) ");
    function_head(out, u, f);
    fprintf(
        out,
        " {\n  __asm__(\"push %%rbp; push %%rbx; push %%r12; push %%r13; push %%r14; "
        "push %%r15; mov %%rsp, (%%rdi); mov %%rsi, %%rsp; pop %%r15; pop %%r14; "
        "pop %%r13; pop %%r12; pop %%rbx; pop %%rbp; ret\");\n}\n");
    free(labels);
    return;
  }
  function_head(out, u, f);
  fprintf(out, " {\n");
  for (uint32_t k = 0; k < f->register_count; k++) {
    fprintf(out, "  %s%s r%u", w.twice ? "volatile " : "", types[f->types[k]], k);
    if (k < f->parameter_count) {
      fprintf(out, is_struct(f->parameters + k) ? " = (u64)&p%u" : " = p%u", k);
    } else {
      fprintf(out, f->types[k] == MT_V128 ? " = {0}" : " = 0");
    }
    fprintf(out, ";\n");
  }
  if (has_operation(f, MO_ALLOCATE)) {
    fprintf(out, "  void *stack = stack_save();\n");
  }
  for (size_t k = 0; k < f->object_count; k++) {
    fprintf(out, "  u8 o%zu[%llu] __attribute__((aligned(%u)));\n", k,
            (unsigned long long)(f->objects[k].size ? f->objects[k].size : 1),
            f->objects[k].alignment);
  }
  for (size_t k = 0; k < f->label_count; k++) {
    labels[k][0] = f->labels[k];
    labels[k][1] = (uint32_t)k;
  }
  qsort(labels, f->label_count, sizeof *labels, compare_labels);
  for (size_t i = 0; i < f->count; i++) {
    for (; label < f->label_count && labels[label][0] == i; label++) {
      fprintf(out, "L%u:;\n", labels[label][1]);
    }
    write_operation(&w, f->code + i);
  }
  fprintf(out, "}\n");
  free(labels);
}

void machine_write_c(const MachineUnit *u, FILE *out) {
  fprintf(out, "/* %s */\n%s%s", u->file ? u->file : "", has_vectors(u) ? vectors : "",
          prelude);
  for (size_t i = 0; i < u->function_count; i++) {
    if (has_operation(u->functions[i], MO_ALLOCATE)) {
      fputs(stack_pointer, out);
      break;
    }
  }
  for (size_t i = 0; i < u->function_count; i++) {
    define_structs(out, u->functions[i]);
  }
  for (uint32_t i = 0; i < u->symbol_count; i++) {
    const MachineSymbol *s = u->symbols + i;
    if (s->place == MD_CODE) {
      function_head(out, u, u->functions[s->function]);
    } else if (s->place == MD_UNDEFINED && s->is_function) {
      fprintf(out, "extern void y%u(void)", i);
    } else {
      if (has_bytes(s)) {
        define_data_type(out, u, i);
      }
      if (s->place == MD_TLS_DATA || s->place == MD_TLS_ZERO) {
        continue; /* C has no declaration of a static one before its definition. */
      }
      fprintf(out, s->binding == MB_LOCAL && s->place != MD_UNDEFINED ? "static "
                                                                      : "extern ");
      declare(out, u, i);
    }
    attributes(out, s);
    fprintf(out, ";\n");
  }
  declare_twice(out, u);
  for (int threads = 1; threads >= 0; threads--) {
    for (uint32_t i = 0; i < u->symbol_count; i++) {
      const MachineSymbol *s = u->symbols + i;
      if (s->place == MD_CODE || s->place == MD_UNDEFINED ||
          (s->place == MD_TLS_DATA || s->place == MD_TLS_ZERO) != threads) {
        continue;
      }
      fprintf(out, s->binding == MB_LOCAL ? "static " : "");
      declare(out, u, i);
      if (threads) {
        attributes(out, s);
      }
      if (s->alignment > 1) {
        fprintf(out, " __attribute__((aligned(%u)))", s->alignment);
      }
      if (has_bytes(s) && s->size) {
        initialize(out, u, i);
      }
      fprintf(out, ";\n");
    }
  }
  for (size_t i = 0; i < u->function_count; i++) {
    write_function(out, u, u->functions[i]);
  }
}
