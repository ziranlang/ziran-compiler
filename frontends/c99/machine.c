/* Turns the typed tree of a C file into the operations of machine/unit.h. The parser
 * has settled the types. What C leaves open is decided here: which variables live in
 * registers, how a bit-field is read and how System V passes a struct. */
#include "machine.h"
#include "c99.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { NONE = 0xffffffffu };

/* Where a value lives: a variable's register, or bytes at a base plus an offset. */
typedef struct {
  enum { IN_REGISTER, AT_OBJECT, AT_SYMBOL, AT_ADDRESS } kind;

  uint32_t at;    /* a register, stack object or symbol */
  uint32_t owner; /* AT_ADDRESS: one more than the stack object that it lies in, or 0 */
  int64_t offset; /* in bytes */
  CType *type;    /* of the object, with its qualifiers */
  CMember *member; /* of a bit-field */
  int in_union;    /* reached through a member of a union */
} Place;

typedef struct Label {
  const char *name;
  uint32_t label;
  struct Label *next;
} Label;

typedef struct SwitchCase {
  int64_t value;
  uint32_t label;
  struct SwitchCase *next;
} SwitchCase;

typedef struct Choice {
  struct Choice *outer;
  SwitchCase *cases;
  size_t count;
  uint32_t other;
  int wide;
} Choice;

typedef struct NamedSymbol {
  const char *name;
  uint32_t symbol;
  struct NamedSymbol *next;
} NamedSymbol;

typedef struct TextSymbol {
  const char *bytes;
  size_t size;
  unsigned align;
  uint32_t symbol;
  struct TextSymbol *next;
} TextSymbol;

typedef struct Waiting {
  CVar *var;
  struct Waiting *next;
} Waiting;

enum { TABLE = 1024 };

typedef struct {
  C99 *c;
  Arena *arena;
  MachineUnit *u;
  MachineFunction *f;
  CType *result;
  int live;    /* whether the next operation can be reached */
  int aliases; /* any access may touch what one of another type does */
  uint32_t break_label, continue_label;
  Choice *choice;
  Label *labels;
  MachineOp nowhere; /* takes the operations that nothing reaches */
  NamedSymbol *names[TABLE];
  TextSymbol *texts[TABLE];
  Waiting *first, **last; /* functions and objects that are used and not yet written */
  unsigned locals;
  uint32_t allocated;   /* the lowest array of variable length in this block, or NONE */
  const CExpr *dropped; /* the expression whose value nothing uses */
} Reader;

static uint32_t value(Reader *r, CExpr *e);
static Place place_of(Reader *r, CExpr *e);
static void statement(Reader *r, CStmt *s);
static uint32_t symbol_of(Reader *r, CVar *var);
static void begin_object(Reader *r, uint32_t object, CType *type, CExpr *init);

static _Noreturn void refuse(Reader *r, const CExpr *e, const char *what) {
  c99_error(r->c, e->line, e->file, "%s is not supported in C for Linux yet", what);
}

/* ---------- operations ---------- */

static MachineOp *emit(Reader *r, unsigned op, unsigned type, uint32_t to, uint32_t a,
                       uint32_t b) {
  if (!r->live) {
    r->nowhere = (MachineOp){.op = (unsigned char)op};
    return &r->nowhere;
  }
  return machine_op(r->f, op, type, to, a, b);
}

static uint32_t fresh(Reader *r, unsigned type) {
  return machine_register(r->f, type);
}

static uint32_t constant(Reader *r, unsigned type, int64_t bits) {
  uint32_t to = fresh(r, type);
  emit(r, MO_CONST, type, to, NONE, NONE)->value = bits;
  return to;
}

static uint32_t float_constant(Reader *r, unsigned type, double number) {
  int64_t bits = 0;
  if (type == MT_F32) {
    float single = (float)number;
    memcpy(&bits, &single, sizeof single);
  } else {
    memcpy(&bits, &number, sizeof number);
  }
  return constant(r, type, bits);
}

static uint32_t binary(Reader *r, unsigned op, unsigned type, uint32_t a, uint32_t b) {
  uint32_t to = fresh(r, type);
  emit(r, op, type, to, a, b);
  return to;
}

static uint32_t unary(Reader *r, unsigned op, unsigned type, unsigned result,
                      uint32_t a) {
  uint32_t to = fresh(r, result);
  emit(r, op, type, to, a, NONE);
  return to;
}

static uint32_t convert_kind(Reader *r, unsigned kind, unsigned from, unsigned to,
                             uint32_t a) {
  uint32_t result = fresh(r, to);
  MachineOp *op = emit(r, MO_CONVERT, from, result, a, NONE);
  op->kind = (unsigned char)kind;
  op->result = (unsigned char)to;
  return result;
}

static uint32_t compare(Reader *r, unsigned kind, unsigned type, uint32_t a,
                        uint32_t b) {
  uint32_t to = fresh(r, MT_I32);
  emit(r, MO_COMPARE, type, to, a, b)->kind = (unsigned char)kind;
  return to;
}

static uint32_t new_label(Reader *r) {
  return machine_label(r->f);
}

static void place_label(Reader *r, uint32_t label) {
  machine_place(r->f, label);
  r->live = 1;
}

static void jump(Reader *r, uint32_t label) {
  emit(r, MO_JUMP, MT_VOID, NONE, label, NONE);
  r->live = 0;
}

static void branch(Reader *r, unsigned type, uint32_t a, uint32_t yes, uint32_t no) {
  emit(r, MO_BRANCH, type, NONE, a, yes)->c = no;
  r->live = 0;
}

/* ---------- types ---------- */

static unsigned machine_type(CType *type) {
  switch (type->kind) {
  case C_LONG:
  case C_ULONG:
  case C_LLONG:
  case C_ULLONG:
  case C_POINTER:
  case C_ARRAY:
  case C_FUNCTION:
  case C_RECORD: /* its address */
    return MT_I64;
  case C_ENUM:
    return type->count == 8 ? MT_I64 : MT_I32;
  case C_FLOAT:
    return MT_F32;
  case C_DOUBLE:
    return MT_F64;
  case C_VECTOR:
    return MT_V128;
  case C_VOID:
    return MT_VOID;
  default:
    return MT_I32;
  }
}

static int is_float(unsigned type) {
  return type == MT_F32 || type == MT_F64;
}

static int is_struct(CType *type) {
  return type->kind == C_RECORD;
}

static size_t size_of(Reader *r, CType *type) {
  return type->kind == C_VOID || type->kind == C_FUNCTION ? 1 : c99_sizeof(r->c, type);
}

static unsigned load_kind(CType *type) {
  switch (type->kind) {
  case C_BOOL:
  case C_UCHAR:
    return ML_U8;
  case C_CHAR:
  case C_SCHAR:
    return ML_S8;
  case C_USHORT:
    return ML_U16;
  case C_SHORT:
    return ML_S16;
  default:
    switch (machine_type(type)) {
    case MT_I64:
      return ML_I64;
    case MT_F32:
      return ML_F32;
    case MT_F64:
      return ML_F64;
    case MT_V128:
      return ML_V128;
    default:
      return ML_I32;
    }
  }
}

static unsigned store_kind(CType *type) {
  switch (c99_width(type)) {
  case 1:
    return MS_I8;
  case 2:
    return MS_I16;
  default:
    switch (machine_type(type)) {
    case MT_I64:
      return MS_I64;
    case MT_F32:
      return MS_F32;
    case MT_F64:
      return MS_F64;
    case MT_V128:
      return MS_V128;
    default:
      return MS_I32;
    }
  }
}

/* The low bits of an i32 or i64 as an integer of BITS bits, extended again. */
static uint32_t narrow(Reader *r, unsigned type, uint32_t a, unsigned bits,
                       int is_unsigned) {
  unsigned width = type == MT_I64 ? 64 : 32;
  if (bits >= width) {
    return a;
  }
  if (is_unsigned) {
    uint64_t mask = ((uint64_t)1 << bits) - 1;
    return binary(r, MO_AND, type, a, constant(r, type, (int64_t)mask));
  }
  if (bits == 8 || bits == 16 || bits == 32) {
    return convert_kind(r,
                        bits == 8    ? MV_S8
                        : bits == 16 ? MV_S16
                                     : MV_S32,
                        type, type, a);
  }
  uint32_t count = constant(r, MT_I32, width - bits);
  return binary(r, MO_SAR, type, binary(r, MO_SHL, type, a, count), count);
}

/* The register A, a value of type FROM, as a value of type TO. */
static uint32_t convert(Reader *r, uint32_t a, CType *from, CType *to, const CExpr *e) {
  unsigned old = machine_type(from), new = machine_type(to);
  if (from == to || to->kind == C_VOID || is_struct(to) || new == MT_V128) {
    return a;
  }
  if (from->kind == C_LONG_DOUBLE || to->kind == C_LONG_DOUBLE) {
    refuse(r, e, "calculating with long double");
  }
  if (c99_is_nonreal(from) || c99_is_nonreal(to)) {
    refuse(r, e, "a complex number");
  }
  if (to->kind == C_BOOL) {
    if (from->kind == C_BOOL) {
      return a;
    }
    return compare(r, MC_NE, old, a,
                   is_float(old) ? float_constant(r, old, 0) : constant(r, old, 0));
  }
  if (is_float(new)) {
    if (is_float(old)) {
      return old == new ? a : convert_kind(r, MV_FLOAT, old, new, a);
    }
    if (old == MT_I32 && from->is_unsigned && c99_width(from) == 4) {
      return convert_kind(r, MV_SIGNED, MT_I64, new,
                          convert_kind(r, MV_ZERO, MT_I32, MT_I64, a));
    }
    return convert_kind(r, old == MT_I64 && from->is_unsigned ? MV_UNSIGNED : MV_SIGNED,
                        old, new, a);
  }
  if (is_float(old)) {
    if (new == MT_I64) {
      return convert_kind(r, to->is_unsigned ? MV_TO_UNSIGNED : MV_TO_SIGNED, old,
                          MT_I64, a);
    }
    if (to->is_unsigned && c99_width(to) == 4) {
      return convert_kind(r, MV_WRAP, MT_I64, MT_I32,
                          convert_kind(r, MV_TO_SIGNED, old, MT_I64, a));
    }
    a = convert_kind(r, MV_TO_SIGNED, old, MT_I32, a);
    return narrow(r, MT_I32, a, (unsigned)c99_width(to) * 8, to->is_unsigned);
  }
  if (new == MT_I64) {
    if (old == MT_I64) {
      return a;
    }
    /* A narrow unsigned value has the same bits as an int. */
    return convert_kind(r, from->is_unsigned ? MV_ZERO : MV_SIGN, MT_I32, MT_I64, a);
  }
  if (old == MT_I64) {
    a = convert_kind(r, MV_WRAP, MT_I64, MT_I32, a);
  }
  size_t before = c99_width(from), after = c99_width(to);
  if (after < 4 && (old == MT_I64 || before > after ||
                    (before == after && from->is_unsigned != to->is_unsigned) ||
                    (before < after && !from->is_unsigned && to->is_unsigned))) {
    a = narrow(r, MT_I32, a, (unsigned)after * 8, to->is_unsigned);
  }
  return a;
}

/* ---------- symbols ---------- */

static unsigned text_hash(const char *text, size_t size) {
  unsigned hash = 2166136261u;
  for (size_t i = 0; i < size; i++) {
    hash = (hash ^ (unsigned char)text[i]) * 16777619u;
  }
  return hash % TABLE;
}

/* The bytes of a constant without a name, shared by equal ones. */
static uint32_t text_symbol(Reader *r, const char *bytes, size_t length, size_t size,
                            unsigned align) {
  char *data = source_alloc(r->arena, size ? size : 1);
  memcpy(data, bytes, length < size ? length : size);
  TextSymbol **list = &r->texts[text_hash(data, size)];
  for (TextSymbol *t = *list; t; t = t->next) {
    if (t->size == size && t->align == align && !memcmp(t->bytes, data, size)) {
      return t->symbol;
    }
  }
  TextSymbol *t = source_alloc(r->arena, sizeof *t);
  *t = (TextSymbol){.bytes = data, .size = size, .align = align, .next = *list};
  t->symbol = machine_symbol(r->u, (MachineSymbol){.binding = MB_LOCAL,
                                                   .place = MD_CONST,
                                                   .alignment = align,
                                                   .size = size,
                                                   .bytes = (unsigned char *)data});
  *list = t;
  return t->symbol;
}

static uint32_t string_symbol(Reader *r, CExpr *e) {
  size_t element = e->type->base ? c99_width(e->type->base) : 1;
  return text_symbol(r, e->text, e->length, e->length + element, (unsigned)element);
}

static void wait_for(Reader *r, CVar *var) {
  Waiting *w = source_alloc(r->arena, sizeof *w);
  w->var = var;
  *r->last = w;
  r->last = &w->next;
}

/* A function that only has `inline` definitions stays inside its file. */
static int is_local(CVar *var) {
  return var->storage == 1 ||
         (var->type->kind == C_FUNCTION && var->function && !var->external);
}

static CVar *real_variable(CVar *var) {
  while (var->definition && var->definition != var) {
    var = var->definition;
  }
  return var;
}

/* The symbol of a function or of an object that lives as long as the program. */
static uint32_t symbol_of(Reader *r, CVar *var) {
  var = real_variable(var);
  if (var->slot >= 0) {
    return (uint32_t)var->slot;
  }
  int function = var->type->kind == C_FUNCTION;
  int defined = function ? var->function != NULL : var->defined;
  const char *name = var->attributes.link_name ? var->attributes.link_name : var->name;
  int local = is_local(var);
  NamedSymbol **list = &r->names[text_hash(name, strlen(name))];
  if (!local) {
    /* A block can declare a name that the file does not know. */
    for (NamedSymbol *n = *list; n; n = n->next) {
      if (!strcmp(n->name, name)) {
        var->slot = (int)n->symbol;
        return n->symbol;
      }
    }
  }
  uint32_t symbol = machine_symbol(
      r->u, (MachineSymbol){.name = name,
                            .binding = local                  ? MB_LOCAL
                                       : var->attributes.weak ? MB_WEAK
                                                              : MB_GLOBAL,
                            .place = MD_UNDEFINED,
                            .is_function = (unsigned char)function,
                            .is_thread_local = var->attributes.thread_local_object,
                            .hidden = var->attributes.hidden});
  var->slot = (int)symbol;
  if (!local) {
    NamedSymbol *n = source_alloc(r->arena, sizeof *n);
    *n = (NamedSymbol){name, symbol, *list};
    *list = n;
  }
  if (defined) {
    wait_for(r, var);
  }
  return symbol;
}

/* ---------- constants ---------- */

/* What data can hold: a number, or the address of a symbol plus a number. */
typedef struct {
  int is_float, has_symbol;
  uint32_t symbol;
  int64_t bits;
  double number;
} Constant;

static int constant_of(Reader *r, CExpr *e, Constant *k);

static int64_t integer_bits(int64_t bits, CType *type) {
  switch (type->kind) {
  case C_BOOL:
    return bits != 0;
  case C_CHAR:
  case C_SCHAR:
    return (int8_t)bits;
  case C_UCHAR:
    return (uint8_t)bits;
  case C_SHORT:
    return (int16_t)bits;
  case C_USHORT:
    return (uint16_t)bits;
  case C_INT:
    return (int32_t)bits;
  case C_UINT:
    return (uint32_t)bits;
  case C_ENUM:
    return type->count == 8    ? bits
           : type->is_unsigned ? (int64_t)(uint32_t)bits
                               : (int64_t)(int32_t)bits;
  default:
    return bits;
  }
}

/* Whether a constant is not zero, or -1 for the address of a weak symbol, which may be
 * missing. */
static int constant_truth(const Reader *r, const Constant *k) {
  if (k->has_symbol) {
    return r->u->symbols[k->symbol].binding == MB_WEAK ? -1 : 1;
  }
  return k->is_float ? k->number != 0 : k->bits != 0;
}

static int convert_constant(const Reader *r, Constant *k, CType *from, CType *to) {
  unsigned new = machine_type(to);
  if (from->kind == C_LONG_DOUBLE || to->kind == C_LONG_DOUBLE) {
    return 0;
  }
  if (is_float(new)) {
    if (k->has_symbol) {
      return 0;
    }
    if (!k->is_float) {
      k->number = from->is_unsigned ? (double)(uint64_t)k->bits : (double)k->bits;
      if (new == MT_F32) {
        k->number = from->is_unsigned ? (float)(uint64_t)k->bits : (float)k->bits;
      }
    } else if (new == MT_F32) {
      k->number = (float)k->number;
    }
    k->is_float = 1;
    return 1;
  }
  if (k->is_float) {
    k->is_float = 0;
    if (to->kind == C_BOOL) {
      k->bits = k->number != 0;
      return 1;
    }
    if (!(k->number > -0x1p63 && k->number < 0x1p64)) {
      return 0;
    }
    k->bits = k->number < 0 ? (int64_t)k->number : (int64_t)(uint64_t)k->number;
  }
  if (k->has_symbol) {
    if (to->kind == C_BOOL) {
      int truth = constant_truth(r, k);
      *k = (Constant){.bits = truth};
      return truth >= 0;
    }
    return new == MT_I64;
  }
  k->bits = integer_bits(k->bits, to);
  return 1;
}

/* The address of an object that does not move, for data. */
static int constant_address(Reader *r, CExpr *e, Constant *k) {
  switch (e->kind) {
  case CX_NAME: {
    CVar *var = real_variable((CVar *)e->cast);
    if (var->type->kind != C_FUNCTION && !var->is_global && var->storage == 0) {
      return 0;
    }
    if (var->attributes.thread_local_object) {
      return 0;
    }
    *k = (Constant){.has_symbol = 1, .symbol = symbol_of(r, var)};
    return 1;
  }
  case CX_STRING:
    *k = (Constant){.has_symbol = 1, .symbol = string_symbol(r, e)};
    return 1;
  case CX_MEMBER: {
    CMember *m = (CMember *)e->b;
    if (m->bit_field ||
        !(e->op ? constant_of(r, e->a, k) : constant_address(r, e->a, k))) {
      return 0;
    }
    k->bits += (int64_t)m->offset;
    return !k->is_float;
  }
  case CX_INDEX: {
    Constant index;
    if (!constant_of(r, e->a, k) || k->is_float || !constant_of(r, e->b, &index) ||
        index.is_float || index.has_symbol) {
      return 0;
    }
    k->bits += index.bits * (int64_t)size_of(r, e->a->type->base);
    return 1;
  }
  case CX_UNARY:
    return e->op == '*' && constant_of(r, e->a, k) && !k->is_float;
  case CX_CAST:
    return e->type->kind == C_POINTER && constant_address(r, e->a, k);
  default:
    return 0;
  }
}

/* The type of E before an array or function in it became a pointer. */
static CType *whole_type(CExpr *e) {
  switch (e->kind) {
  case CX_NAME:
    return ((CVar *)e->cast)->type;
  case CX_MEMBER: {
    CMember *m = (CMember *)e->b;
    return m->type->kind == C_ARRAY ? m->type : e->type;
  }
  case CX_INDEX:
    return e->a->type->base;
  case CX_UNARY:
    return e->op == '*' ? e->a->type->base : e->type;
  case CX_COMPOUND:
    return e->cast;
  case CX_COMMA:
    return whole_type(e->b);
  default:
    return e->type;
  }
}

static int is_address(CExpr *e) {
  int kind = whole_type(e)->kind;
  return kind == C_ARRAY || kind == C_FUNCTION || e->kind == CX_STRING;
}

static int constant_binary(const Reader *r, CExpr *e, const Constant *a,
                           const Constant *b, Constant *k) {
  CType *type = e->a->type;
  *k = (Constant){0};
  if (a->is_float != b->is_float) {
    return 0;
  }
  if (a->is_float) {
    double x = a->number, y = b->number;
    k->is_float = 1;
    switch (e->op) {
    case '+':
      k->number = x + y;
      break;
    case '-':
      k->number = x - y;
      break;
    case '*':
      k->number = x * y;
      break;
    case '/':
      k->number = x / y;
      break;
    default:
      k->is_float = 0;
      k->bits = e->op == '<'                   ? x < y
                : e->op == '>'                 ? x > y
                : e->op == C_TOK_LESS_EQUAL    ? x <= y
                : e->op == C_TOK_GREATER_EQUAL ? x >= y
                : e->op == C_TOK_EQUAL         ? x == y
                                               : x != y;
    }
    if (type->kind == C_FLOAT) {
      k->number = (float)k->number;
    }
    return 1;
  }
  int is_unsigned = type->is_unsigned || type->kind == C_POINTER;
  uint64_t x = (uint64_t)a->bits, y = (uint64_t)b->bits;
  int64_t sx = a->bits, sy = b->bits;
  if (a->has_symbol || b->has_symbol) {
    if (a->has_symbol && b->has_symbol) {
      if (a->symbol != b->symbol) {
        return 0;
      }
    } else if ((e->op == C_TOK_EQUAL || e->op == C_TOK_NOT_EQUAL) &&
               !(a->has_symbol ? b : a)->bits) {
      int truth = constant_truth(r, a->has_symbol ? a : b);
      k->bits = e->op == C_TOK_NOT_EQUAL ? truth : !truth;
      return truth >= 0;
    } else if (a->has_symbol && (e->op == '+' || e->op == '-')) {
      *k = *a;
      k->bits = (int64_t)(e->op == '+' ? x + y : x - y);
      return 1;
    } else if (e->op == '+') {
      *k = *b;
      k->bits = (int64_t)(x + y);
      return 1;
    } else {
      return 0;
    }
  }
  uint64_t bits;
  switch (e->op) {
  case '+':
    bits = x + y;
    break;
  case '-':
    bits = x - y;
    break;
  case '*':
    bits = x * y;
    break;
  case '/':
  case '%':
    if (!y || (!is_unsigned && sx == INT64_MIN && sy == -1)) {
      return 0;
    }
    bits = is_unsigned ? (e->op == '/' ? x / y : x % y)
                       : (uint64_t)(e->op == '/' ? sx / sy : sx % sy);
    break;
  case C_TOK_SHIFT_LEFT:
  case C_TOK_SHIFT_RIGHT:
    if (y >= c99_width(type) * 8) {
      return 0;
    }
    bits = e->op == C_TOK_SHIFT_LEFT ? x << y
           : is_unsigned             ? x >> y
                                     : (uint64_t)(sx >> y);
    break;
  case '&':
    bits = x & y;
    break;
  case '^':
    bits = x ^ y;
    break;
  case '|':
    bits = x | y;
    break;
  case '<':
    bits = is_unsigned ? x < y : sx < sy;
    break;
  case '>':
    bits = is_unsigned ? x > y : sx > sy;
    break;
  case C_TOK_LESS_EQUAL:
    bits = is_unsigned ? x <= y : sx <= sy;
    break;
  case C_TOK_GREATER_EQUAL:
    bits = is_unsigned ? x >= y : sx >= sy;
    break;
  case C_TOK_EQUAL:
    bits = x == y;
    break;
  case C_TOK_NOT_EQUAL:
    bits = x != y;
    break;
  default:
    return 0;
  }
  k->bits = integer_bits((int64_t)bits, e->type);
  return 1;
}

/* Whether E is a constant, and which. Never reads a variable. */
static int constant_of(Reader *r, CExpr *e, Constant *k) {
  Constant a, b;
  *k = (Constant){0};
  if (is_address(e)) {
    return constant_address(r, e, k);
  }
  switch (e->kind) {
  case CX_INT:
    k->bits = integer_bits((int64_t)e->integer, e->type);
    return 1;
  case CX_FLOAT:
    k->is_float = 1;
    k->number = e->type->kind == C_FLOAT ? (float)e->number : e->number;
    return 1;
  case CX_CAST:
    return e->type->kind != C_VOID && constant_of(r, e->a, k) &&
           convert_constant(r, k, e->a->type, e->type);
  case CX_UNARY:
    if (e->op == '&') {
      return constant_address(r, e->a, k);
    }
    if (e->op != '-' && e->op != '+' && e->op != '~' && e->op != '!') {
      return 0;
    }
    if (!constant_of(r, e->a, k)) {
      return 0;
    }
    if (e->op == '!') {
      int truth = constant_truth(r, k);
      *k = (Constant){.bits = !truth};
      return truth >= 0;
    }
    if (k->has_symbol) {
      return 0;
    }
    if (k->is_float) {
      k->number = e->op == '-' ? -k->number : k->number;
      return e->op != '~';
    }
    k->bits = e->op == '-'   ? (int64_t)(0 - (uint64_t)k->bits)
              : e->op == '~' ? ~k->bits
                             : k->bits;
    k->bits = integer_bits(k->bits, e->type);
    return 1;
  case CX_BINARY:
    if (!constant_of(r, e->a, &a) || !constant_of(r, e->b, &b)) {
      return 0;
    }
    if (e->type->kind == C_POINTER) {
      int swapped = e->b->type->kind == C_POINTER;
      Constant *index = swapped ? &a : &b;
      if (index->has_symbol || index->is_float) {
        return 0;
      }
      index->bits *= (int64_t)size_of(r, e->type->base);
    }
    if (!constant_binary(r, e, &a, &b, k)) {
      return 0;
    }
    if (e->op == '-' && e->a->type->kind == C_POINTER &&
        e->b->type->kind == C_POINTER) {
      k->bits /= (int64_t)size_of(r, e->a->type->base);
    }
    return 1;
  case CX_LOGICAL:
    if (!constant_of(r, e->a, &a)) {
      return 0;
    }
    k->bits = constant_truth(r, &a);
    if (k->bits < 0) {
      return 0;
    }
    if (e->op == C_TOK_LOGICAL_AND ? !k->bits : k->bits) {
      return 1;
    }
    if (!constant_of(r, e->b, &b)) {
      return 0;
    }
    k->bits = constant_truth(r, &b);
    return k->bits >= 0;
  case CX_CONDITIONAL: {
    if (e->op || !constant_of(r, e->a, &a)) {
      return 0;
    }
    int yes = constant_truth(r, &a);
    return yes >= 0 && constant_of(r, yes ? e->b : e->c, k);
  }
  case CX_BSWAP:
    if (!constant_of(r, e->a, &a) || a.has_symbol || a.is_float) {
      return 0;
    }
    for (size_t i = 0, bytes = c99_width(e->type); i < bytes; i++) {
      k->bits = (int64_t)((uint64_t)k->bits << 8 | ((uint64_t)a.bits >> 8 * i & 255));
    }
    return 1;
  default:
    return 0;
  }
}

/* ---------- data ---------- */

typedef struct {
  Reader *r;
  unsigned char *bytes;
  size_t size;
  MachineAddress *addresses;
  size_t count, capacity;
} Data;

static void write_value(Data *d, size_t offset, CType *type, CMember *member, CExpr *e);

static void write_list(Data *d, size_t offset, CExpr *list) {
  for (CExpr *item = list->args; item; item = item->next) {
    write_value(d, offset + (size_t)item->integer, item->cast, (CMember *)item->b,
                item->c);
  }
}

static void write_bits(Data *d, size_t offset, const void *bits, size_t size) {
  if (offset + size > d->size) {
    zx_error("an initializer writes behind its object");
  }
  memcpy(d->bytes + offset, bits, size);
  /* A later value for the same place takes that of an earlier one. */
  for (size_t i = 0; i < d->count; i++) {
    if (d->addresses[i].offset < offset + size && offset < d->addresses[i].offset + 8) {
      d->addresses[i--] = d->addresses[--d->count];
    }
  }
}

static void write_value(Data *d, size_t offset, CType *type, CMember *member,
                        CExpr *e) {
  Reader *r = d->r;
  if (e->kind == CX_INITIALIZER) {
    write_list(d, offset, e);
    return;
  }
  if (e->kind == CX_COMPOUND && (type->kind == C_RECORD || type->kind == C_ARRAY)) {
    write_value(d, offset, type, NULL, e->b);
    return;
  }
  if (type->kind == C_ARRAY && e->kind == CX_STRING) {
    size_t size = size_of(r, type);
    write_bits(d, offset, e->text, e->length < size ? e->length : size);
    return;
  }
  Constant k;
  if (type->kind == C_LONG_DOUBLE || !c99_is_scalar(type) || !constant_of(r, e, &k) ||
      !convert_constant(r, &k, e->type, type)) {
    c99_error(r->c, e->line, e->file, "the initializer of static data is not constant");
  }
  if (k.has_symbol) {
    write_bits(d, offset, &k.bits, 8);
    if (d->count == d->capacity) {
      d->capacity = d->capacity ? d->capacity * 2 : 16;
      d->addresses = realloc(d->addresses, d->capacity * sizeof *d->addresses);
      if (!d->addresses) {
        zx_error("out of memory");
      }
    }
    memset(d->bytes + offset, 0, 8);
    d->addresses[d->count++] = (MachineAddress){offset, k.symbol, k.bits};
    return;
  }
  if (k.is_float) {
    float single = (float)k.number;
    if (type->kind == C_FLOAT) {
      write_bits(d, offset, &single, sizeof single);
    } else {
      write_bits(d, offset, &k.number, sizeof k.number);
    }
    return;
  }
  if (member) {
    uint64_t mask =
        member->bit_width == 64 ? ~(uint64_t)0 : ((uint64_t)1 << member->bit_width) - 1;
    for (unsigned i = 0; i < member->bit_width; i++) {
      unsigned bit = member->bit_offset + i;
      unsigned char *byte = d->bytes + offset + bit / 8;
      *byte = (unsigned char)((*byte & ~(1u << bit % 8)) |
                              (((uint64_t)k.bits & mask) >> i & 1) << bit % 8);
    }
    return;
  }
  write_bits(d, offset, &k.bits, c99_width(type));
}

static int address_order(const void *a, const void *b) {
  uint64_t x = ((const MachineAddress *)a)->offset;
  uint64_t y = ((const MachineAddress *)b)->offset;
  return (x > y) - (x < y);
}

static int is_const(CType *type) {
  while (type->kind == C_ARRAY) {
    type = type->base;
  }
  return (type->qualifiers & C_QUAL_CONST) && !(type->qualifiers & C_QUAL_VOLATILE);
}

/* Fills SYMBOL with an object of TYPE that begins as INIT says, or as zero. */
static void define_data(Reader *r, uint32_t symbol, CType *type, CExpr *init,
                        size_t align) {
  size_t natural = c99_align(type), size = c99_sizeof(r->c, type), filled = size;
  Data d = {.r = r, .size = size};
  if (init && init->kind == CX_INITIALIZER) {
    /* The values of a flexible array lie behind the struct. */
    for (CExpr *item = init->args; item; item = item->next) {
      size_t end = (size_t)item->integer + size_of(r, item->cast);
      filled = end > filled && !item->b ? end : filled;
    }
  }
  int empty = 1;
  if (init) {
    d.size = filled;
    d.bytes = source_alloc(r->arena, filled ? filled : 1);
    write_value(&d, 0, type, NULL, init);
    for (size_t i = 0; i < filled && empty; i++) {
      empty = !d.bytes[i];
    }
    empty &= !d.count;
  }
  if (d.count) {
    qsort(d.addresses, d.count, sizeof *d.addresses, address_order);
  }
  uint32_t first = (uint32_t)r->u->address_count;
  for (size_t i = 0; i < d.count; i++) {
    machine_address(r->u, d.addresses[i]);
  }
  MachineSymbol *s = r->u->symbols + symbol;
  s->size = filled;
  s->alignment = (uint32_t)(align > natural ? align : natural);
  s->bytes = empty ? NULL : d.bytes;
  s->first_address = first;
  s->address_count = (uint32_t)d.count;
  if (s->is_thread_local) {
    s->place = empty ? MD_TLS_ZERO : MD_TLS_DATA;
  } else if (is_const(type)) {
    s->place = MD_CONST;
    s->bytes = d.bytes ? d.bytes : source_alloc(r->arena, filled ? filled : 1);
  } else {
    s->place = empty ? MD_ZERO : MD_DATA;
  }
  free(d.addresses);
}

/* ---------- places ---------- */

static uint32_t new_object(Reader *r, CType *type, size_t align) {
  size_t natural = c99_align(type);
  uint32_t object = machine_object(r->f, c99_sizeof(r->c, type),
                                   (uint32_t)(align > natural ? align : natural));
  r->f->objects[object].kept = 1;
  return object;
}

static Place object_place(uint32_t object, CType *type) {
  return (Place){.kind = AT_OBJECT, .at = object, .type = type};
}

/* The address of a place in a register, for an operation that takes its offset too. */
static uint32_t base_of(Reader *r, const Place *p, int64_t *offset) {
  if (p->kind == AT_ADDRESS) {
    *offset = p->offset;
    return p->at;
  }
  uint32_t to = fresh(r, MT_I64);
  emit(r, p->kind == AT_OBJECT ? MO_STACK : MO_SYMBOL, MT_VOID, to, p->at, NONE)
      ->value = 0;
  *offset = p->offset;
  return to;
}

/* The address itself. The caller says whether it can leave the function. */
static uint32_t address_of(Reader *r, const Place *p, int leaves) {
  if (leaves && (p->kind == AT_OBJECT || (p->kind == AT_ADDRESS && p->owner))) {
    r->f->objects[p->kind == AT_OBJECT ? p->at : p->owner - 1].kept = 0;
  }
  if (p->kind == AT_ADDRESS) {
    return p->offset ? binary(r, MO_ADD, MT_I64, p->at, constant(r, MT_I64, p->offset))
                     : p->at;
  }
  uint32_t to = fresh(r, MT_I64);
  emit(r, p->kind == AT_OBJECT ? MO_STACK : MO_SYMBOL, MT_VOID, to, p->at, NONE)
      ->value = p->offset;
  return to;
}

/* The smallest aligned bytes that hold a bit-field. */
static unsigned bit_chunk(const CMember *m, uint64_t *at, unsigned *shift) {
  uint64_t first = m->offset * 8 + m->bit_offset, last = first + m->bit_width - 1;
  unsigned bytes = 1;
  while (first / (bytes * 8) != last / (bytes * 8)) {
    bytes *= 2;
  }
  *at = first / (bytes * 8) * bytes;
  *shift = (unsigned)(first % (bytes * 8));
  return bytes;
}

static const unsigned char chunk_loads[9] = {
    [1] = ML_U8, [2] = ML_U16, [4] = ML_I32, [8] = ML_I64};
static const unsigned char chunk_stores[9] = {
    [1] = MS_I8, [2] = MS_I16, [4] = MS_I32, [8] = MS_I64};

/* An access of another width than the member's type. P has the member's offset in it.
 */
static Place chunk_place(const Place *p, uint64_t at) {
  Place chunk = *p;
  chunk.offset += (int64_t)at - (int64_t)p->member->offset;
  return chunk;
}

/* Whether an access to P may touch what one of another type does. Bit-fields count,
 * since they are read and written in units of another width. */
static unsigned char may_alias(const Reader *r, const Place *p) {
  int kind = p->type->kind;
  return r->aliases || p->in_union || p->member || kind == C_CHAR || kind == C_SCHAR ||
         kind == C_UCHAR || kind == C_VECTOR;
}

static uint32_t load_bits(Reader *r, const Place *p, unsigned *type) {
  uint64_t at;
  unsigned shift, bytes = bit_chunk(p->member, &at, &shift);
  Place chunk = chunk_place(p, at);
  *type = bytes == 8 ? MT_I64 : MT_I32;
  int64_t offset;
  uint32_t base = base_of(r, &chunk, &offset), to = fresh(r, *type);
  MachineOp *op = emit(r, MO_LOAD, *type, to, base, NONE);
  op->kind = chunk_loads[bytes];
  op->aliases = 1;
  op->value = offset;
  op->is_volatile = (p->type->qualifiers & C_QUAL_VOLATILE) != 0;
  return to;
}

static uint32_t load(Reader *r, const Place *p) {
  if (p->kind == IN_REGISTER) {
    /* A copy: the variable can change before the value is used. */
    return unary(r, MO_COPY, machine_type(p->type), machine_type(p->type), p->at);
  }
  if (p->member) {
    const CMember *m = p->member;
    uint64_t at;
    unsigned type, shift, bytes = bit_chunk(m, &at, &shift);
    uint32_t chunk = load_bits(r, p, &type);
    unsigned width = type == MT_I64 ? 64 : 32;
    int is_unsigned = m->type->is_unsigned || m->type->kind == C_BOOL;
    uint32_t bits;
    if (is_unsigned) {
      bits = shift ? binary(r, MO_SHR, type, chunk, constant(r, MT_I32, shift)) : chunk;
      if (shift + m->bit_width < bytes * 8) {
        bits = narrow(r, type, bits, m->bit_width, 1);
      }
    } else {
      unsigned left = width - shift - m->bit_width;
      bits = left ? binary(r, MO_SHL, type, chunk, constant(r, MT_I32, left)) : chunk;
      bits = left + shift
                 ? binary(r, MO_SAR, type, bits, constant(r, MT_I32, left + shift))
                 : bits;
    }
    unsigned wanted = machine_type(m->bit_width < 32 ? c99_int_type(C_INT) : m->type);
    if (wanted != type) {
      bits = convert_kind(r,
                          wanted == MT_I32 ? MV_WRAP
                          : is_unsigned    ? MV_ZERO
                                           : MV_SIGN,
                          type, wanted, bits);
    }
    return bits;
  }
  if (is_struct(p->type) || p->type->kind == C_ARRAY || p->type->kind == C_FUNCTION) {
    return address_of(r, p, !is_struct(p->type));
  }
  int64_t offset;
  uint32_t base = base_of(r, p, &offset);
  unsigned type = machine_type(p->type);
  uint32_t to = fresh(r, type);
  if (p->type->qualifiers & C_QUAL_ATOMIC) {
    MachineOp *op = emit(
        r, MO_ATOMIC, type, to,
        offset ? binary(r, MO_ADD, MT_I64, base, constant(r, MT_I64, offset)) : base,
        NONE);
    op->kind = MA_LOAD;
    op->size = (unsigned char)c99_width(p->type);
    return op->size < 4 ? narrow(r, type, to, op->size * 8u, p->type->is_unsigned) : to;
  }
  MachineOp *op = emit(r, MO_LOAD, type, to, base, NONE);
  op->kind = (unsigned char)load_kind(p->type);
  op->aliases = may_alias(r, p);
  op->value = offset;
  op->is_volatile = (p->type->qualifiers & C_QUAL_VOLATILE) != 0;
  return to;
}

static void copy_struct(Reader *r, uint32_t to, uint32_t from, CType *type) {
  size_t size = c99_sizeof(r->c, type), align = c99_align(type);
  if (!size) {
    return;
  }
  MachineOp *op = emit(r, MO_MOVE, MT_VOID, NONE, to, from);
  op->value = (int64_t)size;
  while (align > 1 && op->kind < 6) {
    op->kind++;
    align /= 2;
  }
  op->is_volatile = (type->qualifiers & C_QUAL_VOLATILE) != 0;
}

/* Writes a value that has the type of the place. Returns it as the place now holds it.
 */
static uint32_t store(Reader *r, const Place *p, uint32_t a) {
  if (p->kind == IN_REGISTER) {
    emit(r, MO_COPY, machine_type(p->type), p->at, a, NONE);
    return a;
  }
  if (is_struct(p->type)) {
    copy_struct(r, address_of(r, p, 0), a, p->type);
    return a;
  }
  if (p->member) {
    const CMember *m = p->member;
    uint64_t at;
    unsigned type, shift, bytes = bit_chunk(m, &at, &shift);
    unsigned given = machine_type(
        m->bit_width < 32 && m->type->kind != C_BOOL ? c99_int_type(C_INT) : m->type);
    Place chunk = chunk_place(p, at);
    uint64_t mask =
        m->bit_width == 64 ? ~(uint64_t)0 : ((uint64_t)1 << m->bit_width) - 1;
    uint32_t bits = a;
    type = bytes == 8 ? MT_I64 : MT_I32;
    if (given != type) {
      bits = convert_kind(r, type == MT_I32 ? MV_WRAP : MV_ZERO, given, type, bits);
    }
    if (m->bit_width < bytes * 8) {
      uint32_t old = load_bits(r, p, &type);
      bits = binary(r, MO_AND, type, bits, constant(r, type, (int64_t)mask));
      if (shift) {
        bits = binary(r, MO_SHL, type, bits, constant(r, MT_I32, shift));
      }
      old = binary(r, MO_AND, type, old, constant(r, type, (int64_t)~(mask << shift)));
      bits = binary(r, MO_OR, type, old, bits);
    }
    int64_t offset;
    uint32_t base = base_of(r, &chunk, &offset);
    MachineOp *op = emit(r, MO_STORE, type, NONE, base, bits);
    op->kind = chunk_stores[bytes];
    op->aliases = 1;
    op->value = offset;
    op->is_volatile = (p->type->qualifiers & C_QUAL_VOLATILE) != 0;
    return narrow(r, given, a, m->bit_width, m->type->is_unsigned);
  }
  int64_t offset;
  uint32_t base = base_of(r, p, &offset);
  unsigned type = machine_type(p->type);
  if (p->type->qualifiers & C_QUAL_ATOMIC) {
    MachineOp *op = emit(
        r, MO_ATOMIC, type, NONE,
        offset ? binary(r, MO_ADD, MT_I64, base, constant(r, MT_I64, offset)) : base,
        a);
    op->kind = MA_STORE;
    op->size = (unsigned char)c99_width(p->type);
    return a;
  }
  MachineOp *op = emit(r, MO_STORE, type, NONE, base, a);
  op->kind = (unsigned char)store_kind(p->type);
  op->aliases = may_alias(r, p);
  op->value = offset;
  op->is_volatile = (p->type->qualifiers & C_QUAL_VOLATILE) != 0;
  return a;
}

/* A constant index as a number of elements, else 0 and `*index` untouched. */
static int constant_index(Reader *r, CExpr *e, int64_t *index) {
  Constant k;
  if (!constant_of(r, e, &k) || k.is_float || k.has_symbol) {
    return 0;
  }
  *index = k.bits;
  return 1;
}

static uint32_t wide_value(Reader *r, CExpr *e) {
  return convert(r, value(r, e), e->type,
                 c99_int_type(e->type->is_unsigned ? C_ULONG : C_LONG), e);
}

/* A pointer plus or minus an integer, as a place of what it points to. */
static Place moved_place(Reader *r, CExpr *pointer, CExpr *index, int back,
                         CType *element) {
  Place p;
  if (is_address(pointer) && pointer->kind != CX_CONDITIONAL) {
    p = place_of(r, pointer);
  } else {
    p = (Place){.kind = AT_ADDRESS, .at = value(r, pointer)};
  }
  p.type = element;
  p.member = NULL;
  int64_t size = (int64_t)size_of(r, element), count;
  if (constant_index(r, index, &count)) {
    p.offset += (back ? -count : count) * size;
    return p;
  }
  uint32_t at = wide_value(r, index);
  if (size != 1) {
    at = binary(r, MO_MUL, MT_I64, at, constant(r, MT_I64, size));
  }
  int64_t offset;
  uint32_t base = base_of(r, &p, &offset);
  p.owner = p.kind == AT_OBJECT ? p.at + 1 : p.kind == AT_ADDRESS ? p.owner : 0;
  p.at = binary(r, back ? MO_SUB : MO_ADD, MT_I64, base, at);
  p.kind = AT_ADDRESS;
  p.offset = offset;
  return p;
}

static Place place_of(Reader *r, CExpr *e) {
  switch (e->kind) {
  case CX_NAME: {
    CVar *var = real_variable((CVar *)e->cast);
    if (!var->is_global && var->storage == 0) {
      if (var->slot >= 0) {
        return object_place((uint32_t)var->slot, var->type);
      }
      if (var->type->length) {
        return (Place){.kind = AT_ADDRESS, .at = var->reg, .type = var->type};
      }
      return (Place){.kind = IN_REGISTER, .at = var->reg, .type = var->type};
    }
    return (Place){.kind = AT_SYMBOL, .at = symbol_of(r, var), .type = var->type};
  }
  case CX_STRING:
    return (Place){.kind = AT_SYMBOL, .at = string_symbol(r, e), .type = e->type};
  case CX_MEMBER: {
    CMember *m = (CMember *)e->b;
    CType *owner = e->op ? e->a->type->base : e->a->type;
    Place p;
    if (e->op ? is_address(e->a) : 1) {
      p = place_of(r, e->a);
    } else {
      p = (Place){.kind = AT_ADDRESS, .at = value(r, e->a)};
    }
    p.offset += (int64_t)m->offset;
    p.member = m->bit_field ? m : NULL;
    p.in_union |= owner->record->is_union || m->in_union;
    p.type = m->type;
    unsigned outer = owner->qualifiers & (C_QUAL_CONST | C_QUAL_VOLATILE);
    if (outer & ~m->type->qualifiers) {
      CType *type = source_alloc(r->arena, sizeof *type);
      *type = *m->type;
      type->qualifiers |= outer;
      p.type = type;
    }
    return p;
  }
  case CX_INDEX:
    return moved_place(r, e->a, e->b, 0, e->a->type->base);
  case CX_UNARY:
    if (e->op == '*') {
      CType *type = e->a->type->base;
      if (e->a->kind == CX_BINARY && (e->a->op == '+' || e->a->op == '-') &&
          e->a->a->type->kind == C_POINTER && c99_is_integer(e->a->b->type)) {
        return moved_place(r, e->a->a, e->a->b, e->a->op == '-', type);
      }
      if (is_address(e->a)) {
        Place p = place_of(r, e->a);
        p.type = type;
        return p;
      }
      if (e->a->kind == CX_UNARY && e->a->op == '&') {
        Place p = place_of(r, e->a->a);
        p.type = type;
        return p;
      }
      return (Place){.kind = AT_ADDRESS, .at = value(r, e->a), .type = type};
    }
    break;
  case CX_COMPOUND: {
    uint32_t object = new_object(r, e->cast, 0);
    Place p = object_place(object, e->cast);
    begin_object(r, object, e->cast, e->b);
    return p;
  }
  case CX_COMMA:
    value(r, e->a);
    return place_of(r, e->b);
  case CX_CAST:
    if (is_struct(e->type)) {
      return place_of(r, e->a);
    }
    break;
  default:
    break;
  }
  if (is_struct(e->type) || e->type->kind == C_POINTER) {
    /* A struct that a call or a choice made. A choice can be a member of a union. */
    return (Place){
        .kind = AT_ADDRESS, .at = value(r, e), .type = e->type, .in_union = 1};
  }
  refuse(r, e, "this expression as a place in memory");
}

/* ---------- objects with initializers ---------- */

static int covers(Reader *r, CType *type, const CExpr *list) {
  /* Whether the values fill every byte, so that nothing has to be cleared first. */
  uint64_t bytes = 0, end = 0;
  for (const CExpr *item = list->args; item; item = item->next) {
    if (item->b || item->integer < end || item->c->kind == CX_INITIALIZER ||
        item->cast->kind == C_ARRAY) {
      return 0;
    }
    end = item->integer + c99_sizeof(r->c, item->cast);
    bytes += end - item->integer;
  }
  return bytes == c99_sizeof(r->c, type);
}

static void fill_place(Reader *r, const Place *whole, CExpr *list);

static void begin_place(Reader *r, const Place *p, CExpr *e) {
  if (e->kind == CX_INITIALIZER) {
    fill_place(r, p, e);
    return;
  }
  if (p->type->kind == C_ARRAY) {
    if (e->kind == CX_COMPOUND) {
      e = e->b;
      fill_place(r, p, e);
      return;
    }
    /* Text: its bytes are a constant, and what is left of the array is zero. */
    size_t size = c99_sizeof(r->c, p->type);
    uint32_t text =
        text_symbol(r, e->text, e->length, size, (unsigned)c99_width(p->type->base));
    uint32_t from = fresh(r, MT_I64);
    emit(r, MO_SYMBOL, MT_VOID, from, text, NONE);
    emit(r, MO_MOVE, MT_VOID, NONE, address_of(r, p, 0), from)->value = (int64_t)size;
    return;
  }
  uint32_t a = value(r, e);
  if (p->member && p->type->kind == C_BOOL) {
    store(r, p, a);
    return;
  }
  store(r, p, convert(r, a, e->type, p->type, e));
}

static void clear_place(Reader *r, const Place *p, size_t size) {
  if (size) {
    emit(r, MO_FILL, MT_VOID, NONE, address_of(r, p, 0), NONE)->value = (int64_t)size;
  }
}

static void fill_place(Reader *r, const Place *whole, CExpr *list) {
  /* Values that name the same place twice are rare, and the last one stays. */
  if (!covers(r, whole->type, list)) {
    clear_place(r, whole, c99_sizeof(r->c, whole->type));
  }
  for (CExpr *item = list->args; item; item = item->next) {
    Place p = *whole;
    p.offset += (int64_t)item->integer;
    p.member = (CMember *)item->b;
    p.type = item->cast;
    begin_place(r, &p, item->c);
  }
}

static void begin_object(Reader *r, uint32_t object, CType *type, CExpr *init) {
  Place p = object_place(object, type);
  if (is_struct(type) && init->kind != CX_INITIALIZER) {
    store(r, &p, value(r, init));
    return;
  }
  /* A large table of constants comes from data in one piece. */
  if (init->kind == CX_INITIALIZER && c99_sizeof(r->c, type) >= 64) {
    int fixed = 1, count = 0;
    Constant k;
    for (CExpr *item = init->args; item && fixed; item = item->next, count++) {
      fixed = !item->b &&
              (item->c->kind == CX_STRING
                   ? item->cast->kind == C_ARRAY || constant_of(r, item->c, &k)
                   : item->c->kind != CX_INITIALIZER && c99_is_scalar(item->cast) &&
                         constant_of(r, item->c, &k));
    }
    if (fixed && count >= 8) {
      uint32_t data = machine_symbol(r->u, (MachineSymbol){.binding = MB_LOCAL});
      CType fixed_type = *type;
      define_data(r, data, type, init, 0);
      r->u->symbols[data].place = MD_CONST;
      if (!r->u->symbols[data].bytes) {
        r->u->symbols[data].bytes = source_alloc(r->arena, c99_sizeof(r->c, type));
      }
      uint32_t from = fresh(r, MT_I64);
      emit(r, MO_SYMBOL, MT_VOID, from, data, NONE);
      copy_struct(r, address_of(r, &p, 0), from, &fixed_type);
      return;
    }
  }
  begin_place(r, &p, init);
}

/* ---------- calls ---------- */

/* Joins the System V classes of the scalars in TYPE, which begins at OFFSET. */
static void classify(Reader *r, CType *type, size_t offset, unsigned char halves[2]) {
  if (type->kind == C_RECORD) {
    for (CMember *m = type->record->members; m; m = m->next) {
      if (m->bit_field) {
        for (size_t bit = m->bit_offset; m->name && bit < m->bit_offset + m->bit_width;
             bit += 8) {
          halves[(offset + m->offset + bit / 8) / 8] = MP_INTEGER;
        }
      } else {
        classify(r, m->type, offset + m->offset, halves);
      }
    }
    return;
  }
  if (type->kind == C_ARRAY) {
    size_t size = c99_sizeof(r->c, type->base);
    for (size_t i = 0; i < type->count; i++) {
      classify(r, type->base, offset + i * size, halves);
    }
    return;
  }
  unsigned kind =
      is_float(machine_type(type)) || type->kind == C_VECTOR ? MP_FLOAT : MP_INTEGER;
  if (type->kind == C_LONG_DOUBLE) {
    kind = MP_MEMORY;
  }
  unsigned char *half = &halves[offset / 8];
  if (*half != MP_INTEGER) {
    *half = (unsigned char)kind;
  }
}

static int is_packed(CType *type) {
  while (type->kind == C_ARRAY) {
    type = type->base;
  }
  if (type->kind != C_RECORD) {
    return 0;
  }
  for (CMember *m = type->record->members; m; m = m->next) {
    if (m->packed || type->record->packed || is_packed(m->type)) {
      return 1;
    }
  }
  return 0;
}

/* How System V passes a value of TYPE. */
static MachineValue value_of_type(Reader *r, CType *type) {
  MachineValue v = {.type = (unsigned char)machine_type(type)};
  if (type->kind == C_LONG_DOUBLE) {
    c99_error(r->c, r->f ? r->f->line : 0, r->u->file,
              "passing a long double is not supported in C for Linux yet");
  }
  if (!is_struct(type)) {
    return v;
  }
  size_t size = c99_sizeof(r->c, type), align = c99_align(type);
  v.type = MT_VOID;
  v.size = (uint32_t)size;
  v.alignment = (unsigned char)(align > 128 ? 128 : align);
  if (size > 16 || is_packed(type)) {
    v.halves[0] = MP_MEMORY;
    return v;
  }
  classify(r, type, 0, v.halves);
  if (v.halves[0] == MP_MEMORY || v.halves[1] == MP_MEMORY) {
    v.halves[0] = MP_MEMORY;
    v.halves[1] = MP_NONE;
  } else if (v.halves[0] == MP_NONE) {
    /* Eight bytes of padding only, which System V gives no register. */
    v.halves[0] = MP_FLOAT;
  }
  return v;
}

/* Calls that the processor does itself. Returns whether NAME was one. */
static int simple_call(Reader *r, CExpr *e, const char *name, uint32_t *result) {
  Constant size;
  int dropped = r->dropped == e;
  CExpr *a = e->args, *b = a ? a->next : NULL, *third = b ? b->next : NULL;
  if ((!strcmp(name, "memcpy") || !strcmp(name, "memset")) && third && !third->next &&
      constant_of(r, third, &size) && !size.has_symbol && size.bits >= 0 &&
      size.bits <= 4096) {
    Constant byte;
    int fill = name[3] == 's';
    if (fill && (!constant_of(r, b, &byte) || byte.has_symbol)) {
      return 0;
    }
    /* Neither address stays anywhere, so the objects can still be kept inside. */
    Place to = moved_place(r, a, &(CExpr){.kind = CX_INT, .type = c99_int_type(C_LONG)},
                           0, c99_int_type(C_VOID));
    uint32_t at = address_of(r, &to, 0), from = NONE;
    if (!fill) {
      Place p =
          moved_place(r, b, &(CExpr){.kind = CX_INT, .type = c99_int_type(C_LONG)}, 0,
                      c99_int_type(C_VOID));
      from = address_of(r, &p, 0);
    }
    if (size.bits) {
      MachineOp *op = emit(r, fill ? MO_FILL : MO_MOVE, MT_VOID, NONE, at, from);
      op->value = size.bits;
      op->kind = fill ? (unsigned char)byte.bits : 0;
    }
    *result = at;
    if (!dropped) {
      address_of(r, &to, 1);
    }
    return 1;
  }
  if (a && !b && e->type->kind == C_DOUBLE && !strcmp(name, "fabs")) {
    *result = unary(r, MO_ABS, MT_F64, MT_F64, value(r, a));
    return 1;
  }
  if (a && !b && e->type->kind == C_DOUBLE && !strcmp(name, "sqrt")) {
    /* The function sets errno for a negative number, which the processor does not. */
    uint32_t x = value(r, a), to = fresh(r, MT_F64);
    uint32_t negative = new_label(r), done = new_label(r);
    emit(r, MO_COPY, MT_F64, to, unary(r, MO_SQRT, MT_F64, MT_F64, x), NONE);
    branch(r, MT_I32, compare(r, MC_LT, MT_F64, x, float_constant(r, MT_F64, 0)),
           negative, done);
    place_label(r, negative);
    if (r->live) {
      MachineValue argument = {.type = MT_F64, .halves = {MP_FLOAT}, .reg = x};
      MachineCall made = {.count = 1, .fixed = 1, .result = argument};
      made.result.reg = 0;
      emit(r, MO_CALL, MT_VOID, to, symbol_of(r, real_variable((CVar *)e->a->cast)),
           machine_call(r->f, made, &argument));
    }
    jump(r, done);
    place_label(r, done);
    *result = to;
    return 1;
  }
  if (b && !third && e->type->kind == C_DOUBLE && !strcmp(name, "copysign")) {
    uint32_t x = value(r, a);
    *result = binary(r, MO_COPYSIGN, MT_F64, x, value(r, b));
    return 1;
  }
  return 0;
}

static int returns_twice(const CVar *var) {
  static const char *const names[] = {"setjmp",      "_setjmp", "sigsetjmp",
                                      "__sigsetjmp", "vfork",   "getcontext"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(var->name, names[i])) {
      return 1;
    }
  }
  return var->attributes.returns_twice;
}

static uint32_t call(Reader *r, CExpr *e) {
  CVar *var = NULL;
  CType *type = e->a->type->kind == C_FUNCTION ? e->a->type : e->a->type->base;
  if (e->a->kind == CX_NAME && ((CVar *)e->a->cast)->type->kind == C_FUNCTION) {
    var = real_variable((CVar *)e->a->cast);
    uint32_t result;
    if (!var->function && simple_call(r, e, var->name, &result)) {
      return result;
    }
  }
  uint32_t target = var ? symbol_of(r, var) : value(r, e->a);
  size_t count = 0;
  for (CExpr *a = e->args; a; a = a->next) {
    count++;
  }
  MachineValue small[8], *values = small;
  if (count > 8) {
    values = malloc(count * sizeof *values);
    if (!values) {
      zx_error("out of memory");
    }
  }
  size_t k = 0;
  for (CExpr *a = e->args; a; a = a->next) {
    values[k] = value_of_type(r, a->type);
    values[k++].reg = value(r, a);
  }
  MachineCall made = {.count = (uint32_t)count,
                      .fixed = (uint32_t)(type->unspecified ? 0 : type->param_count),
                      .variadic = (unsigned char)(type->variadic || type->unspecified),
                      .twice = var && returns_twice(var),
                      .never = var && var->attributes.never_returns};
  if (type->unspecified) {
    made.fixed = (uint32_t)count;
  }
  uint32_t to = NONE, result = NONE;
  if (e->type->kind != C_VOID) {
    made.result = value_of_type(r, e->type);
    if (is_struct(e->type)) {
      uint32_t object = new_object(r, e->type, 0);
      Place p = object_place(object, e->type);
      result = made.result.reg = address_of(r, &p, 0);
    } else {
      result = to = fresh(r, made.result.type);
      if (c99_width(e->type) < 4) {
        made.result.narrow = (unsigned char)(MACHINE_NARROW | load_kind(e->type));
      }
    }
  }
  if (r->live) {
    uint32_t record = machine_call(r->f, made, values);
    emit(r, var ? MO_CALL : MO_CALL_VALUE, MT_VOID, to, target, record);
    if (made.never) {
      r->live = 0;
    }
  }
  if (values != small) {
    free(values);
  }
  return result;
}

/* The next variable argument, as System V keeps them. */
static uint32_t next_argument(Reader *r, CExpr *e) {
  uint32_t list = value(r, e->a);
  MachineValue v = value_of_type(r, e->type);
  size_t size = c99_sizeof(r->c, e->type), align = c99_align(e->type);
  unsigned general = 0, vector = 0;
  if (v.type) {
    general = !is_float(v.type) && v.type != MT_V128;
    vector = !general;
  } else if (v.halves[0] != MP_MEMORY) {
    for (int k = 0; k < 2; k++) {
      general += v.halves[k] == MP_INTEGER;
      vector += v.halves[k] == MP_FLOAT;
    }
  }
  uint32_t at = fresh(r, MT_I64), done = new_label(r);
  if (general || vector) {
    uint32_t stack = new_label(r), here = new_label(r);
    uint32_t offsets[2] = {NONE, NONE};
    for (int k = 0; k < 2; k++) {
      unsigned need = k ? vector : general;
      if (!need) {
        continue;
      }
      offsets[k] = fresh(r, MT_I32);
      MachineOp *op = emit(r, MO_LOAD, MT_I32, offsets[k], list, NONE);
      op->kind = ML_I32;
      op->value = 4 * k;
      uint32_t most = constant(r, MT_I32, k ? 176 - 16 * need : 48 - 8 * need);
      uint32_t next = new_label(r);
      branch(r, MT_I32, compare(r, MC_ULE, MT_I32, offsets[k], most), next, stack);
      place_label(r, next);
    }
    uint32_t save = fresh(r, MT_I64);
    MachineOp *op = emit(r, MO_LOAD, MT_I64, save, list, NONE);
    op->kind = ML_I64;
    op->value = 16;
    uint32_t bases[2] = {NONE, NONE};
    for (int k = 0; k < 2; k++) {
      unsigned need = k ? vector : general;
      if (!need) {
        continue;
      }
      bases[k] = binary(r, MO_ADD, MT_I64, save,
                        convert_kind(r, MV_ZERO, MT_I32, MT_I64, offsets[k]));
      uint32_t after = binary(r, MO_ADD, MT_I32, offsets[k],
                              constant(r, MT_I32, k ? 16 * need : 8 * need));
      op = emit(r, MO_STORE, MT_I32, NONE, list, after);
      op->kind = MS_I32;
      op->value = 4 * k;
    }
    if (!v.type && vector) {
      /* The halves lie apart, so put them together. */
      Place p = object_place(new_object(r, e->type, 8), e->type);
      uint32_t whole = address_of(r, &p, 0);
      int64_t used[2] = {0, 0};
      for (int k = 0; k < 2 && v.halves[k] != MP_NONE; k++) {
        int kind = v.halves[k] == MP_FLOAT;
        size_t bytes = size - 8 * (size_t)k;
        bytes = bytes > 8 ? 8 : bytes;
        uint32_t from = bases[kind];
        if (used[kind]) {
          from = binary(r, MO_ADD, MT_I64, from, constant(r, MT_I64, used[kind]));
        }
        uint32_t half =
            k ? binary(r, MO_ADD, MT_I64, whole, constant(r, MT_I64, 8)) : whole;
        emit(r, MO_MOVE, MT_VOID, NONE, half, from)->value = (int64_t)bytes;
        used[kind] += kind ? 16 : 8;
      }
      emit(r, MO_COPY, MT_I64, at, whole, NONE);
    } else {
      emit(r, MO_COPY, MT_I64, at, bases[vector ? 1 : 0], NONE);
    }
    jump(r, done);
    place_label(r, stack);
    (void)here;
  }
  uint32_t area = fresh(r, MT_I64);
  MachineOp *op = emit(r, MO_LOAD, MT_I64, area, list, NONE);
  op->kind = ML_I64;
  op->value = 8;
  if (align > 8) {
    area =
        binary(r, MO_AND, MT_I64,
               binary(r, MO_ADD, MT_I64, area, constant(r, MT_I64, (int64_t)align - 1)),
               constant(r, MT_I64, -(int64_t)align));
  }
  emit(r, MO_COPY, MT_I64, at, area, NONE);
  uint32_t behind = binary(r, MO_ADD, MT_I64, area,
                           constant(r, MT_I64, (int64_t)((size + 7) / 8 * 8)));
  op = emit(r, MO_STORE, MT_I64, NONE, list, behind);
  op->kind = MS_I64;
  op->value = 8;
  jump(r, done);
  place_label(r, done);
  Place p = {.kind = AT_ADDRESS, .at = at, .type = e->type};
  return load(r, &p);
}

/* ---------- expressions ---------- */

static uint32_t truth(Reader *r, uint32_t a, unsigned type, int wanted) {
  uint32_t zero = is_float(type) ? float_constant(r, type, 0) : constant(r, type, 0);
  return compare(r, wanted ? MC_NE : MC_EQ, type, a, zero);
}

static unsigned comparison(int op, int is_unsigned) {
  switch (op) {
  case '<':
    return is_unsigned ? MC_ULT : MC_LT;
  case '>':
    return is_unsigned ? MC_UGT : MC_GT;
  case C_TOK_LESS_EQUAL:
    return is_unsigned ? MC_ULE : MC_LE;
  case C_TOK_GREATER_EQUAL:
    return is_unsigned ? MC_UGE : MC_GE;
  case C_TOK_EQUAL:
    return MC_EQ;
  case C_TOK_NOT_EQUAL:
    return MC_NE;
  default:
    return MC_KINDS;
  }
}

/* Goes to YES if E is not zero, else to NO. */
static void condition(Reader *r, CExpr *e, uint32_t yes, uint32_t no) {
  Constant k;
  if (constant_of(r, e, &k) && constant_truth(r, &k) >= 0) {
    jump(r, constant_truth(r, &k) ? yes : no);
    return;
  }
  if (e->kind == CX_UNARY && e->op == '!') {
    condition(r, e->a, no, yes);
    return;
  }
  if (e->kind == CX_LOGICAL) {
    uint32_t next = new_label(r);
    if (e->op == C_TOK_LOGICAL_AND) {
      condition(r, e->a, next, no);
    } else {
      condition(r, e->a, yes, next);
    }
    place_label(r, next);
    condition(r, e->b, yes, no);
    return;
  }
  uint32_t a = value(r, e);
  unsigned type = machine_type(e->type);
  if (is_float(type)) {
    a = truth(r, a, type, 1);
    type = MT_I32;
  }
  branch(r, type, a, yes, no);
}

static uint32_t integer_operation(Reader *r, int op, CType *type, uint32_t a,
                                  uint32_t b, const CExpr *e) {
  unsigned kind = machine_type(type), code;
  int is_unsigned = type->is_unsigned;
  switch (op) {
  case '+':
    code = MO_ADD;
    break;
  case '-':
    code = MO_SUB;
    break;
  case '*':
    code = MO_MUL;
    break;
  case '/':
    code = is_unsigned ? MO_UDIV : MO_DIV;
    break;
  case '%':
    code = is_unsigned ? MO_UREM : MO_REM;
    break;
  case '&':
    code = MO_AND;
    break;
  case '|':
    code = MO_OR;
    break;
  case '^':
    code = MO_XOR;
    break;
  case C_TOK_SHIFT_LEFT:
    code = MO_SHL;
    break;
  case C_TOK_SHIFT_RIGHT:
    code = is_unsigned ? MO_SHR : MO_SAR;
    break;
  default:
    refuse(r, e, "this operator");
  }
  if (type->kind == C_LONG_DOUBLE) {
    refuse(r, e, "calculating with long double");
  }
  if (c99_is_nonreal(type)) {
    refuse(r, e, "a complex number");
  }
  return binary(r, code, kind, a, b);
}

/* The count of a shift is an i32. */
static uint32_t shift_count(Reader *r, uint32_t count, CType *type) {
  return machine_type(type) == MT_I64 ? convert_kind(r, MV_WRAP, MT_I64, MT_I32, count)
                                      : count;
}

static uint32_t binary_value(Reader *r, CExpr *e) {
  CType *left = e->a->type, *right = e->b->type;
  unsigned test = comparison(e->op, left->is_unsigned || left->kind == C_POINTER);
  if (test != MC_KINDS) {
    if (left->kind == C_LONG_DOUBLE) {
      refuse(r, e, "calculating with long double");
    }
    uint32_t a = value(r, e->a), b = value(r, e->b);
    if (is_float(machine_type(left))) {
      test = comparison(e->op, 0);
    }
    return compare(r, test, machine_type(left), a, b);
  }
  if (left->kind == C_POINTER && right->kind == C_POINTER) {
    uint32_t a = value(r, e->a), b = value(r, e->b);
    uint32_t bytes = binary(r, MO_SUB, MT_I64, a, b);
    size_t size = size_of(r, left->base);
    return size == 1
               ? bytes
               : binary(r, MO_DIV, MT_I64, bytes, constant(r, MT_I64, (int64_t)size));
  }
  if (e->type->kind == C_POINTER) {
    int swapped = left->kind != C_POINTER;
    Place p = moved_place(r, swapped ? e->b : e->a, swapped ? e->a : e->b, e->op == '-',
                          e->type->base);
    return address_of(r, &p, 1);
  }
  uint32_t a = value(r, e->a), b = value(r, e->b);
  if (e->op == C_TOK_SHIFT_LEFT || e->op == C_TOK_SHIFT_RIGHT) {
    b = shift_count(r, b, right);
  }
  return integer_operation(r, e->op, e->type, a, b, e);
}

/* e->a OP= BY, or ++ and -- without BY. C lets a compiler choose which side it reads
 * first. This reads BY before the object, as GCC and Clang do: in x |= f(), f can
 * change x. */
static uint32_t change(Reader *r, CExpr *e, int op, CExpr *by, int keep_old) {
  CType *type = e->type, *work = type;
  uint32_t b;
  if (type->kind == C_POINTER) {
    int64_t size = (int64_t)size_of(r, type->base), count = 1;
    if (!by || constant_index(r, by, &count)) {
      b = constant(r, MT_I64, count * size);
    } else {
      b = wide_value(r, by);
      if (size != 1) {
        b = binary(r, MO_MUL, MT_I64, b, constant(r, MT_I64, size));
      }
    }
  } else if (by) {
    b = value(r, by);
    work = by->type;
    if (op == C_TOK_SHIFT_LEFT || op == C_TOK_SHIFT_RIGHT) {
      b = shift_count(r, b, by->type);
      work = c99_promote(r->c, type);
    }
  } else if (is_float(machine_type(type))) {
    b = float_constant(r, machine_type(type), 1);
  } else {
    work = c99_promote(r->c, type);
    b = constant(r, machine_type(work), 1);
  }
  Place p = place_of(r, e->a);
  if (p.type->qualifiers & C_QUAL_ATOMIC) {
    refuse(r, e, "changing an atomic object with an operator");
  }
  uint32_t old = load(r, &p), changed;
  if (type->kind == C_POINTER) {
    changed = binary(r, op == '-' ? MO_SUB : MO_ADD, MT_I64, old, b);
  } else {
    changed = integer_operation(r, op, work, convert(r, old, type, work, e), b, e);
    changed = convert(r, changed, work, type, e);
  }
  uint32_t kept = store(r, &p, changed);
  return keep_old ? old : kept;
}

/* E as a register that holds 0 or 1, or either of two values. */
static uint32_t chosen(Reader *r, CExpr *e) {
  unsigned type = machine_type(e->type);
  uint32_t to = type == MT_VOID ? NONE : fresh(r, type);
  uint32_t yes = new_label(r), no = new_label(r), done = new_label(r);
  if (e->kind == CX_LOGICAL) {
    condition(r, e, yes, no);
    place_label(r, yes);
    emit(r, MO_CONST, MT_I32, to, NONE, NONE)->value = 1;
    jump(r, done);
    place_label(r, no);
    emit(r, MO_CONST, MT_I32, to, NONE, NONE)->value = 0;
    jump(r, done);
    place_label(r, done);
    return to;
  }
  if (e->op) {
    /* a ?: b evaluates a once. */
    uint32_t a = value(r, e->a);
    unsigned given = machine_type(e->a->type);
    uint32_t test = is_float(given) ? truth(r, a, given, 1) : a;
    branch(r, is_float(given) ? MT_I32 : given, test, yes, no);
    place_label(r, yes);
    emit(r, MO_COPY, type, to, convert(r, a, e->a->type, e->type, e), NONE);
  } else {
    condition(r, e->a, yes, no);
    place_label(r, yes);
    uint32_t a = value(r, e->b);
    if (to != NONE) {
      emit(r, MO_COPY, type, to, convert(r, a, e->b->type, e->type, e), NONE);
    }
  }
  jump(r, done);
  place_label(r, no);
  uint32_t b = value(r, e->c);
  if (to != NONE) {
    emit(r, MO_COPY, type, to, convert(r, b, e->c->type, e->type, e), NONE);
  }
  jump(r, done);
  place_label(r, done);
  return to;
}

static uint32_t atomic(Reader *r, CExpr *e) {
  uint32_t at = value(r, e->a);
  CType *object = e->a->type->base;
  unsigned type = machine_type(object), size = (unsigned)c99_width(object);
  if (e->kind == CX_ATOMIC_LOAD) {
    uint32_t to = fresh(r, type);
    MachineOp *op = emit(r, MO_ATOMIC, type, to, at, NONE);
    op->kind = MA_LOAD;
    op->size = (unsigned char)size;
    return size < 4 ? narrow(r, type, to, size * 8, object->is_unsigned) : to;
  }
  uint32_t b = e->b ? value(r, e->b) : NONE;
  if ((e->kind == CX_ATOMIC_FETCH || e->kind == CX_ATOMIC_UPDATE) &&
      object->kind == C_POINTER) {
    refuse(r, e, "calculating with an atomic pointer");
  }
  if (e->kind == CX_ATOMIC_STORE) {
    /* Only the strongest order needs more than an ordinary store. */
    if (e->integer != 5) {
      MachineOp *op = emit(r, MO_STORE, type, NONE, at, b);
      op->kind = (unsigned char)store_kind(object);
      op->is_volatile = 1;
      op->aliases = 1;
      return NONE;
    }
    MachineOp *op = emit(r, MO_ATOMIC, type, NONE, at, b);
    op->kind = MA_STORE;
    op->size = (unsigned char)size;
    return NONE;
  }
  uint32_t old = fresh(r, type);
  if (e->kind == CX_ATOMIC_COMPARE) {
    uint32_t expected = value(r, e->c);
    Place p = {.kind = AT_ADDRESS, .at = expected, .type = object};
    CType plain = *object;
    plain.qualifiers = 0;
    p.type = &plain;
    uint32_t wanted = load(r, &p);
    if (size < 4) {
      wanted = narrow(r, type, wanted, size * 8, 1);
    }
    MachineOp *op = emit(r, MO_ATOMIC, type, old, at, b);
    op->c = wanted;
    op->kind = MA_COMPARE;
    op->size = (unsigned char)size;
    uint32_t same = compare(r, MC_EQ, type, old, wanted);
    uint32_t different = new_label(r), done = new_label(r);
    branch(r, MT_I32, same, done, different);
    place_label(r, different);
    store(r, &p, old);
    jump(r, done);
    place_label(r, done);
    return same;
  }
  unsigned kind = e->kind == CX_ATOMIC_EXCHANGE ? MA_EXCHANGE
                  : e->op == '+'                ? MA_ADD
                  : e->op == '-'                ? MA_SUB
                  : e->op == '&'                ? MA_AND
                  : e->op == '|'                ? MA_OR
                                                : MA_XOR;
  MachineOp *op = emit(r, MO_ATOMIC, type, old, at, b);
  op->kind = (unsigned char)kind;
  op->size = (unsigned char)size;
  uint32_t result = old;
  if (e->kind == CX_ATOMIC_UPDATE) {
    result = integer_operation(r, e->op, object, old, b, e);
  }
  return size < 4 ? narrow(r, type, result, size * 8, object->is_unsigned) : result;
}

static uint32_t builtin_value(Reader *r, CExpr *e) {
  CExpr *a = e->args, *b = a ? a->next : NULL;
  switch (e->op) {
  case CB_VA_START:
    emit(r, MO_VA_START, MT_VOID, NONE, value(r, a), NONE);
    return NONE;
  case CB_VA_END:
    value(r, a); /* It can change something. */
    return NONE;
  case CB_VA_COPY: {
    uint32_t to = value(r, a);
    MachineOp *op = emit(r, MO_MOVE, MT_VOID, NONE, to, value(r, b));
    op->value = 24;
    op->kind = 3;
    return NONE;
  }
  case CB_CLZ:
    return unary(r, MO_CLZ, machine_type(a->type), MT_I32, value(r, a));
  case CB_UNREACHABLE:
  case CB_TRAP:
    emit(r, e->op == CB_TRAP ? MO_TRAP : MO_UNREACHABLE, MT_VOID, NONE, NONE, NONE);
    r->live = 0;
    return NONE;
  case CB_PAUSE:
    emit(r, MO_PAUSE, MT_VOID, NONE, NONE, NONE);
    return NONE;
  case CB_FENCE:
    emit(r, MO_FENCE, MT_VOID, NONE, NONE, NONE)->kind = (unsigned char)e->integer;
    return NONE;
  case CB_SAVED_REGISTERS:
    emit(r, MO_SAVED_REGISTERS, MT_VOID, NONE, value(r, a), NONE);
    return NONE;
  case CB_SWITCH_STACK: {
    uint32_t save = value(r, a);
    emit(r, MO_SWITCH_STACK, MT_VOID, NONE, save, value(r, b));
    r->live = 0;
    return NONE;
  }
  case CB_OVERFLOW: {
    static const unsigned char kinds[2][3] = {{MF_ADD, MF_SUB, MF_MUL},
                                              {MF_UADD, MF_USUB, MF_UMUL}};
    unsigned type = machine_type(e->cast);
    uint32_t x = convert(r, value(r, a), a->type, e->cast, e);
    uint32_t y = convert(r, value(r, b), b->type, e->cast, e);
    uint32_t at = value(r, b->next), to = fresh(r, type), wrong = fresh(r, MT_I32);
    MachineOp *op = emit(r, MO_OVERFLOW, type, to, x, y);
    op->c = wrong;
    op->kind = kinds[e->cast->is_unsigned != 0][e->integer == '+'   ? 0
                                                : e->integer == '-' ? 1
                                                                    : 2];
    Place p = {.kind = AT_ADDRESS, .at = at, .type = e->cast};
    store(r, &p, to);
    return wrong;
  }
  case CB_SQRT:
  case CB_ABS: {
    unsigned type = machine_type(a->type);
    return unary(r, e->op == CB_SQRT ? MO_SQRT : MO_ABS, type, type, value(r, a));
  }
  case CB_COPYSIGN: {
    uint32_t x = value(r, a);
    return binary(r, MO_COPYSIGN, MT_F64, x, value(r, b));
  }
  case CB_IS_NAN: {
    uint32_t x = value(r, a);
    return compare(r, MC_NE, machine_type(a->type), x, x);
  }
  case CB_IS_INFINITE:
  case CB_IS_FINITE: {
    unsigned type = machine_type(a->type);
    uint32_t size = unary(r, MO_ABS, type, type, value(r, a));
    uint32_t most = float_constant(
        r, type, type == MT_F32 ? 0x1.fffffep+127 : 0x1.fffffffffffffp+1023);
    return compare(r, e->op == CB_IS_FINITE ? MC_LE : MC_GT, type, size, most);
  }
  case CB_SIGN_BIT: {
    unsigned type = machine_type(a->type), bits = type == MT_F32 ? MT_I32 : MT_I64;
    return compare(r, MC_LT, bits, convert_kind(r, MV_BITS, type, bits, value(r, a)),
                   constant(r, bits, 0));
  }
  default:
    refuse(r, e, "this builtin");
  }
}

static uint32_t value(Reader *r, CExpr *e) {
  if (r->f) {
    r->f->line = (uint32_t)e->line;
  }
  if (is_address(e) && e->kind != CX_CONDITIONAL && e->kind != CX_STATEMENTS) {
    if (whole_type(e)->kind == C_FUNCTION && e->kind == CX_UNARY) {
      return value(r, e->a);
    }
    Place p = place_of(r, e);
    return address_of(r, &p, 1);
  }
  switch (e->kind) {
  case CX_INT:
    return constant(r, machine_type(e->type),
                    integer_bits((int64_t)e->integer, e->type));
  case CX_FLOAT:
    return float_constant(r, machine_type(e->type), e->number);
  case CX_NAME:
  case CX_MEMBER:
  case CX_INDEX: {
    Place p = place_of(r, e);
    return load(r, &p);
  }
  case CX_COMPOUND: {
    Place p = place_of(r, e);
    return load(r, &p);
  }
  case CX_CALL:
    return call(r, e);
  case CX_VA_ARG:
    return next_argument(r, e);
  case CX_UNARY: {
    if (e->op == '&') {
      Place p = place_of(r, e->a);
      return address_of(r, &p, 1);
    }
    if (e->op == '*') {
      Place p = place_of(r, e);
      return load(r, &p);
    }
    if (e->op == C_TOK_INCREMENT || e->op == C_TOK_DECREMENT) {
      return change(r, e, e->op == C_TOK_INCREMENT ? '+' : '-', NULL, 0);
    }
    uint32_t a = value(r, e->a);
    unsigned type = machine_type(e->a->type);
    if (e->a->type->kind == C_LONG_DOUBLE) {
      refuse(r, e, "calculating with long double");
    }
    if (e->op == '!') {
      return truth(r, a, type, 0);
    }
    return e->op == '+' ? a : unary(r, e->op == '-' ? MO_NEG : MO_NOT, type, type, a);
  }
  case CX_POSTFIX:
    return change(r, e, e->op == C_TOK_INCREMENT ? '+' : '-', NULL, 1);
  case CX_BINARY:
    return binary_value(r, e);
  case CX_LOGICAL:
  case CX_CONDITIONAL:
    return chosen(r, e);
  case CX_ASSIGN: {
    if (e->op != '=') {
      return change(r, e, e->op, e->b, 0);
    }
    if (is_struct(e->type)) {
      uint32_t from = value(r, e->b);
      Place p = place_of(r, e->a);
      uint32_t to = address_of(r, &p, 0);
      copy_struct(r, to, from, p.type);
      return to;
    }
    uint32_t a = convert(r, value(r, e->b), e->b->type, e->type, e);
    Place p = place_of(r, e->a);
    return store(r, &p, a);
  }
  case CX_CAST: {
    uint32_t a = value(r, e->a);
    return convert(r, a, e->a->type, e->type, e);
  }
  case CX_COMMA:
    value(r, e->a);
    return value(r, e->b);
  case CX_FRAME_ADDRESS: {
    uint32_t to = fresh(r, MT_I64);
    emit(r, MO_FRAME_ADDRESS, MT_VOID, to, NONE, NONE);
    return to;
  }
  case CX_BSWAP: {
    size_t bytes = c99_width(e->type);
    unsigned type = machine_type(e->type);
    uint32_t to = fresh(r, type);
    emit(r, MO_BSWAP, type, to, value(r, e->a), NONE)->kind = (unsigned char)bytes;
    return to;
  }
  case CX_POPCOUNT:
  case CX_CTZ:
    return unary(r, e->kind == CX_CTZ ? MO_CTZ : MO_POPCOUNT, machine_type(e->a->type),
                 MT_I32, value(r, e->a));
  case CX_ATOMIC_LOAD:
  case CX_ATOMIC_STORE:
  case CX_ATOMIC_FETCH:
  case CX_ATOMIC_UPDATE:
  case CX_ATOMIC_EXCHANGE:
  case CX_ATOMIC_COMPARE:
    return atomic(r, e);
  case CX_STATEMENTS: {
    uint32_t last = NONE, allocated = r->allocated;
    for (CStmt *s = e->body->list; s; s = s->next) {
      if (!s->next && s->kind == CS_EXPR) {
        last = value(r, s->expr);
      } else {
        statement(r, s);
      }
    }
    r->allocated = allocated;
    return last;
  }
  case CX_BUILTIN:
    return builtin_value(r, e);
  default:
    refuse(r, e, "this expression");
  }
}

/* ---------- statements ---------- */

static uint32_t named_label(Reader *r, const char *name) {
  for (Label *l = r->labels; l; l = l->next) {
    if (!strcmp(l->name, name)) {
      return l->label;
    }
  }
  Label *l = source_alloc(r->arena, sizeof *l);
  *l = (Label){name, new_label(r), r->labels};
  r->labels = l;
  return l->label;
}

/* Gives an automatic variable its register or stack object. */
static void place_variable(Reader *r, CVar *var) {
  CType *type = var->type;
  if (var->address_taken || !c99_is_scalar(type) || type->kind == C_LONG_DOUBLE ||
      (type->qualifiers & (C_QUAL_VOLATILE | C_QUAL_ATOMIC)) || var->attributes.align) {
    if (type->kind != C_VECTOR || var->address_taken || var->attributes.align) {
      if (type->kind == C_VOID || (type->kind == C_RECORD && !type->record->complete)) {
        c99_error(r->c, var->line, var->file ? var->file : r->u->file,
                  "variable %s has no size", var->name);
      }
      var->slot = (int)new_object(r, type, var->attributes.align);
      return;
    }
  }
  var->reg = fresh(r, machine_type(type));
}

static void local_variable(Reader *r, CVar *var) {
  if (var->storage == 3 || var->storage == 2 || var->type->kind == C_FUNCTION) {
    return;
  }
  if (var->storage == 1) {
    /* It exists once. Two functions can use the same name, so number them. */
    char *name = source_alloc(r->arena, strlen(var->name) + 16);
    sprintf(name, "%s.%u", var->name, ++r->locals);
    uint32_t symbol = machine_symbol(
        r->u, (MachineSymbol){.name = name,
                              .binding = MB_LOCAL,
                              .is_thread_local = var->attributes.thread_local_object});
    var->slot = (int)symbol;
    var->defined = 1;
    define_data(r, symbol, var->type, var->init, var->attributes.align);
    return;
  }
  if (var->type->length) {
    if (var->init) {
      refuse(r, var->init, "an initializer for an array of variable length");
    }
    /* It takes the place below that of the block's last one, also when a loop comes
     * here again, so nothing has to be given back. */
    uint32_t bytes = binary(r, MO_MUL, MT_I64, wide_value(r, var->type->length),
                            constant(r, MT_I64, (int64_t)size_of(r, var->type->base)));
    var->reg = fresh(r, MT_I64);
    emit(r, MO_ALLOCATE, MT_VOID, var->reg, bytes, r->allocated);
    r->allocated = var->reg;
    return;
  }
  place_variable(r, var);
  if (!var->init) {
    return;
  }
  if (var->slot >= 0) {
    begin_object(r, (uint32_t)var->slot, var->type, var->init);
    return;
  }
  uint32_t a = convert(r, value(r, var->init), var->init->type, var->type, var->init);
  emit(r, MO_COPY, machine_type(var->type), var->reg, a, NONE);
}

/* Runs a loop's or switch's body with its own places for break and continue. */
static void body(Reader *r, CStmt *s, uint32_t break_label, uint32_t continue_label) {
  uint32_t outer_break = r->break_label, outer_continue = r->continue_label;
  r->break_label = break_label;
  r->continue_label = continue_label;
  statement(r, s);
  r->break_label = outer_break;
  r->continue_label = outer_continue;
}

static void add_case(Reader *r, CStmt *s) {
  Choice *choice = r->choice;
  if (!choice) {
    c99_error(r->c, s->line, s->file, "case outside a switch");
  }
  uint32_t label = new_label(r);
  uint64_t last = s->expr ? s->last_value : s->case_value;
  if (last - s->case_value > 4096) {
    c99_error(r->c, s->line, s->file, "a case range of more than 4096 values");
  }
  for (uint64_t v = s->case_value;; v++) {
    SwitchCase *c = source_alloc(r->arena, sizeof *c);
    *c = (SwitchCase){choice->wide ? (int64_t)v : (int32_t)v, label, choice->cases};
    choice->cases = c;
    choice->count++;
    if (v == last) {
      break;
    }
  }
  place_label(r, label);
}

static int switch_order(const void *a, const void *b) {
  int64_t x = ((const MachineCase *)a)->value, y = ((const MachineCase *)b)->value;
  return (x > y) - (x < y);
}

static void switch_statement(Reader *r, CStmt *s) {
  uint32_t on = value(r, s->expr), done = new_label(r);
  Choice choice = {
      .outer = r->choice, .other = NONE, .wide = machine_type(s->expr->type) == MT_I64};
  int live = r->live;
  size_t at = r->f->count;
  emit(r, MO_SWITCH, machine_type(s->expr->type), NONE, on, 0);
  r->live = 0;
  r->choice = &choice;
  body(r, s->body, done, r->continue_label);
  r->choice = choice.outer;
  if (r->live) {
    jump(r, done);
  }
  if (live) {
    MachineCase *cases = source_alloc(r->arena, (choice.count + 1) * sizeof *cases);
    size_t n = 0;
    for (SwitchCase *c = choice.cases; c; c = c->next) {
      cases[n++] = (MachineCase){c->value, c->label};
    }
    qsort(cases, n, sizeof *cases, switch_order);
    for (size_t i = 1; i < n; i++) {
      if (cases[i].value == cases[i - 1].value) {
        c99_error(r->c, s->line, s->file, "two cases for %lld",
                  (long long)cases[i].value);
      }
    }
    r->f->code[at].b =
        machine_switch(r->f, choice.other == NONE ? done : choice.other, cases, n);
  }
  place_label(r, done);
}

static void statement(Reader *r, CStmt *s) {
  r->f->line = (uint32_t)s->line;
  switch (s->kind) {
  case CS_BLOCK: {
    uint32_t allocated = r->allocated;
    for (CStmt *item = s->list; item; item = item->next) {
      statement(r, item);
    }
    r->allocated = allocated;
    return;
  }
  case CS_DECL:
    for (CStmt *item = s->list; item; item = item->next) {
      local_variable(r, (CVar *)item->expr);
    }
    return;
  case CS_EXPR:
    if (s->expr) {
      CExpr *e = s->expr;
      while (e->kind == CX_CAST && e->type->kind == C_VOID) {
        e = e->a;
      }
      r->dropped = e;
      value(r, e);
    }
    return;
  case CS_IF: {
    uint32_t yes = new_label(r), no = new_label(r);
    uint32_t done = s->else_body ? new_label(r) : no;
    condition(r, s->expr, yes, no);
    place_label(r, yes);
    statement(r, s->body);
    jump(r, done);
    if (s->else_body) {
      place_label(r, no);
      statement(r, s->else_body);
      jump(r, done);
    }
    place_label(r, done);
    return;
  }
  case CS_WHILE:
  case CS_FOR: {
    /* The test stands behind the body, so a turn takes one jump. */
    uint32_t again = new_label(r), next = new_label(r), test = new_label(r);
    uint32_t done = new_label(r);
    if (s->kind == CS_FOR && s->list) {
      statement(r, s->list);
    }
    jump(r, test);
    place_label(r, again);
    body(r, s->body, done, next);
    jump(r, next);
    place_label(r, next);
    if (s->kind == CS_FOR && s->else_body) {
      statement(r, s->else_body);
    }
    jump(r, test);
    place_label(r, test);
    if (s->expr) {
      condition(r, s->expr, again, done);
    } else {
      jump(r, again);
    }
    place_label(r, done);
    return;
  }
  case CS_DO: {
    uint32_t again = new_label(r), test = new_label(r), done = new_label(r);
    jump(r, again);
    place_label(r, again);
    body(r, s->body, done, test);
    jump(r, test);
    place_label(r, test);
    condition(r, s->expr, again, done);
    place_label(r, done);
    return;
  }
  case CS_SWITCH:
    switch_statement(r, s);
    return;
  case CS_CASE:
    add_case(r, s);
    return;
  case CS_DEFAULT:
    if (!r->choice || r->choice->other != NONE) {
      c99_error(r->c, s->line, s->file, "default outside a switch or twice in one");
    }
    r->choice->other = new_label(r);
    place_label(r, r->choice->other);
    return;
  case CS_BREAK:
  case CS_CONTINUE: {
    uint32_t to = s->kind == CS_BREAK ? r->break_label : r->continue_label;
    if (to == NONE) {
      c99_error(r->c, s->line, s->file, "break or continue outside a loop");
    }
    jump(r, to);
    return;
  }
  case CS_RETURN:
    if (s->expr) {
      uint32_t a = value(r, s->expr);
      if (r->result->kind != C_VOID) {
        if (is_struct(r->result) != is_struct(s->expr->type)) {
          c99_error(r->c, s->line, s->file, "a result of another type");
        }
        a = convert(r, a, s->expr->type, r->result, s->expr);
        emit(r, MO_RETURN, machine_type(r->result), NONE, a, NONE);
        r->live = 0;
        return;
      }
    }
    emit(r, MO_RETURN, MT_VOID, NONE, NONE, NONE);
    r->live = 0;
    return;
  case CS_GOTO:
    jump(r, named_label(r, s->text));
    return;
  case CS_LABEL:
    place_label(r, named_label(r, s->text));
    return;
  case CS_EMPTY:
    return;
  default:
    c99_error(r->c, s->line, s->file, "an unknown statement");
  }
}

/* ---------- files ---------- */

static void write_function(Reader *r, CVar *var) {
  CFn *fn = var->function;
  CType *type = fn->type;
  uint32_t symbol = (uint32_t)var->slot;
  if (var->attributes.align > 1) {
    c99_error(r->c, fn->line, fn->file,
              "the alignment of a function is not supported in C for Linux yet");
  }
  MachineFunction *f = r->f = machine_function(r->u, symbol);
  f->line = (uint32_t)fn->line;
  f->variadic = (unsigned char)type->variadic;
  f->is_inline = var->attributes.is_inline;
  f->always_inline = var->attributes.always_inline;
  f->never_inline = var->attributes.never_inline;
  f->cold = var->attributes.cold;
  f->never_returns = var->attributes.never_returns;
  r->result = type->base;
  r->live = 1;
  r->labels = NULL;
  r->choice = NULL;
  r->break_label = r->continue_label = r->allocated = NONE;
  if (type->base->kind != C_VOID) {
    f->result = value_of_type(r, type->base);
  }
  size_t count = type->param_count;
  f->parameters = calloc(count ? count : 1, sizeof *f->parameters);
  if (!f->parameters) {
    zx_error("out of memory");
  }
  f->parameter_count = (uint32_t)count;
  for (size_t k = 0; k < count; k++) {
    f->parameters[k] = value_of_type(r, type->params[k]);
    fresh(r, machine_type(type->params[k]));
  }
  size_t k = 0;
  for (CVar *p = fn->params; p; p = p->next, k++) {
    if (k == count) {
      c99_error(r->c, fn->line, fn->file, "the parameters of %s do not fit its type",
                fn->name);
    }
    if (!p->name) {
      continue;
    }
    place_variable(r, p);
    if (p->slot < 0) {
      emit(r, MO_COPY, machine_type(p->type), p->reg, (uint32_t)k, NONE);
      continue;
    }
    Place to = object_place((uint32_t)p->slot, p->type);
    store(r, &to, (uint32_t)k);
  }
  statement(r, fn->body);
  if (r->live) {
    f->line = (uint32_t)fn->line;
    unsigned kind = machine_type(type->base);
    int is_main = !strcmp(fn->name, "main");
    if (kind == MT_VOID) {
      emit(r, MO_RETURN, MT_VOID, NONE, NONE, NONE);
    } else if (is_struct(type->base) || var->attributes.never_returns) {
      emit(r, MO_UNREACHABLE, MT_VOID, NONE, NONE, NONE);
    } else {
      (void)is_main; /* main returns 0, and what another function returns is open */
      emit(r, MO_RETURN, kind, NONE,
           is_float(kind) ? float_constant(r, kind, 0) : constant(r, kind, 0), NONE);
    }
  }
  for (size_t i = 0; i < f->label_count; i++) {
    if (f->labels[i] == MACHINE_NONE) {
      for (Label *l = r->labels; l; l = l->next) {
        if (l->label == i) {
          c99_error(r->c, fn->line, fn->file, "label %s is used and not there",
                    l->name);
        }
      }
    } else if (f->labels[i] == f->count) {
      /* Only code that nothing reaches goes there. */
      machine_op(f, MO_UNREACHABLE, MT_VOID, NONE, NONE, NONE);
    }
  }
  r->f = NULL;
}

/* What c99_machine_free needs to know about a unit. */
typedef struct {
  MachineUnit unit;
  Frontend frontend;
} FileUnit;

static C99 *read_file(const CMachineFile *file, FileUnit *made) {
  Frontend *f = &made->frontend;
  Arena *arena = &f->arena;
  size_t count = 0;
  while (file->options && file->options[count]) {
    count++;
  }
  /* The preprocessor wants a definition without its -D. */
  const char **options = source_alloc(arena, (count + 1) * sizeof *options);
  size_t used = 0;
  int strict = 0;
  int aliases = 0;
  for (size_t i = 0; i < count; i++) {
    if (!strcmp(file->options[i], "-fno-strict-aliasing")) {
      aliases = 1;
      i++;
    } else if (strcmp(file->options[i], "-D")) {
      options[used++] = file->options[i];
      strict |= !strncmp(file->options[i], "__STRICT_ANSI__", 15);
    }
  }
  f->c_defines = (void *)options;
  f->compiler_root = file->root;
  FILE *in = fopen(file->path, "rb");
  if (!in || fseek(in, 0, SEEK_END)) {
    zx_error("cannot read %s", file->path);
  }
  long size = ftell(in);
  rewind(in);
  char *text = source_alloc(arena, (size_t)size + 1);
  if (size < 0 || fread(text, 1, (size_t)size, in) != (size_t)size) {
    zx_error("cannot read %s", file->path);
  }
  fclose(in);
  SourceModule *module = source_alloc(arena, sizeof *module);
  module->path = source_text(arena, file->path, strlen(file->path));
  module->source = (Source){
      .path = file->path, .text = text, .length = (size_t)size, .arena = arena};
  C99 *c = source_alloc(arena, sizeof *c);
  c->frontend = f;
  c->module = module;
  c->linux_c = strict ? 2 : 1;
  c->may_alias = aliases;
  c99_frontend(c);
  c99_lex(c, file->path, text, (size_t)size);
  c99_preprocess(c);
  c99_parse(c);
  c99_free_headers(f);
  return c;
}

/* The variables of a file, first one first. */
static CVar **file_variables(C99 *c, size_t *count) {
  size_t n = 0;
  for (CVar *v = c->file_scope->vars; v; v = v->next) {
    n++;
  }
  CVar **list = source_alloc(&c->frontend->arena, (n + 1) * sizeof *list);
  *count = n;
  for (CVar *v = c->file_scope->vars; v; v = v->next) {
    list[--n] = v;
  }
  return list;
}

MachineUnit *c99_machine_unit(const CMachineFile *file) {
  FileUnit *made = calloc(1, sizeof *made);
  if (!made) {
    zx_error("out of memory");
  }
  C99 *c = read_file(file, made);
  Reader *r = source_alloc(&made->frontend.arena, sizeof *r);
  *r = (Reader){.c = c,
                .arena = &made->frontend.arena,
                .u = &made->unit,
                .aliases = c->may_alias};
  r->last = &r->first;
  made->unit.file = source_text(r->arena, file->path, strlen(file->path));
  size_t count;
  CVar **list = file_variables(c, &count);
  for (size_t i = 0; i < count; i++) {
    CVar *var = list[i];
    int defined = var->type->kind == C_FUNCTION ? var->function != NULL : var->defined;
    if (var->storage < 3 && defined && (!is_local(var) || var->attributes.used)) {
      symbol_of(r, var);
    }
  }
  for (Waiting *w = r->first; w; w = w->next) {
    if (w->var->type->kind == C_FUNCTION) {
      write_function(r, w->var);
    } else {
      define_data(r, (uint32_t)w->var->slot, w->var->type, w->var->init,
                  w->var->attributes.align);
    }
  }
  return &made->unit;
}

void c99_machine_free(MachineUnit *unit) {
  if (unit) {
    /* The unit is the first member of its file. */
    source_free(&((FileUnit *)unit)->frontend.arena);
    machine_free(unit);
  }
}

/* ---------- layouts ---------- */

/* Lines for a file that another compiler reads behind the same C file. */

static void member_layouts(Reader *r, FILE *out, CRecord *record, const char *type,
                           size_t offset, const char *path) {
  for (CMember *m = record->members; m; m = m->next) {
    if (!m->name) {
      if (!m->bit_field && m->type->kind == C_RECORD) {
        member_layouts(r, out, m->type->record, type, offset + m->offset, path);
      }
      continue;
    }
    if (strcmp(m->name, "defined")) {
      fprintf(out, "#undef %s\n", m->name); /* The system has macros for some. */
    }
    if (m->bit_field) {
      /* Only a program can see where its bits are. */
      size_t bit = (offset + m->offset) * 8 + m->bit_offset;
      fprintf(out,
              "__attribute__((constructor)) static void ziran_bits_%u(void) {\n"
              "  union { %s of; unsigned char bytes[sizeof(%s)]; } u;\n"
              "  __builtin_memset(&u, 0, sizeof u); u.of.%s%s = -1;\n"
              "  for (unsigned long i = 0; i < sizeof u.bytes * 8; i++)\n"
              "    if ((u.bytes[i / 8] >> i %% 8 & 1) != (i >= %zu && i < %zu)) {\n"
              "      __builtin_printf(\"%%s: bits\\n\", \"%s.%s\"); "
              "__builtin_abort(); }\n}\n",
              ++r->locals, type, type, path, m->name, bit,
              bit + (m->type->kind == C_BOOL ? 1 : m->bit_width), type, m->name);
      continue;
    }
    fprintf(out, "_Static_assert(__builtin_offsetof(%s, %s%s) == %zu, \"%s.%s%s\");\n",
            type, path, m->name, offset + m->offset, type, path, m->name);
    CType *inner = m->type;
    while (inner->kind == C_ARRAY) {
      inner = inner->base;
    }
    if (m->type->kind != C_ARRAY || m->type->count) {
      fprintf(out,
              "_Static_assert(sizeof(((%s *)0)->%s%s) == %zu, \"%s.%s%s: size\");\n",
              type, path, m->name, size_of(r, m->type), type, path, m->name);
    }
    if (m->type->kind == C_RECORD && m->type->record->complete &&
        !strncmp(m->type->record->tag, "<anonymous", 10)) {
      char *longer = source_alloc(r->arena, strlen(path) + strlen(m->name) + 2);
      sprintf(longer, "%s%s.", path, m->name);
      member_layouts(r, out, m->type->record, type, offset + m->offset, longer);
    }
  }
}

static void type_layout(Reader *r, FILE *out, CType *type, const char *name) {
  fprintf(out, "_Static_assert(sizeof(%s) == %zu && _Alignof(%s) == %zu, \"%s\");\n",
          name, size_of(r, type), name, c99_align(type), name);
  if (c99_is_integer(type) && type->kind != C_BOOL &&
      !(type->qualifiers & C_QUAL_ATOMIC)) {
    fprintf(out, "_Static_assert(((%s)-1 < 0) == %d, \"%s: sign\");\n", name,
            !type->is_unsigned, name);
  }
  if (type->kind == C_RECORD) {
    member_layouts(r, out, type->record, name, 0, "");
  }
}

void c99_machine_layouts(const CMachineFile *file, void *stream) {
  FileUnit *made = calloc(1, sizeof *made);
  if (!made) {
    zx_error("out of memory");
  }
  FILE *out = stream;
  C99 *c = read_file(file, made);
  Reader *r = source_alloc(&made->frontend.arena, sizeof *r);
  *r = (Reader){.c = c, .arena = &made->frontend.arena, .u = &made->unit};
  for (CRecord *record = c->file_scope->records; record; record = record->next) {
    if (record->complete && strncmp(record->tag, "<anonymous", 10)) {
      CType type = {.kind = C_RECORD, .record = record};
      char *name = source_alloc(r->arena, strlen(record->tag) + 8);
      sprintf(name, "%s %s", record->is_union ? "union" : "struct", record->tag);
      type_layout(r, out, &type, name);
    }
  }
  for (CVar *v = c->file_scope->vars; v; v = v->next) {
    CType *type = v->type;
    if (v->storage == 4) {
      fprintf(out, "_Static_assert(%s == %lld%s && sizeof(%s) == %zu, \"%s\");\n",
              v->name, (long long)v->enum_value, type->is_unsigned ? "ull" : "ll",
              v->name, c99_width(type), v->name);
    } else if (v->storage == 3 && type->kind != C_VOID && type->kind != C_FUNCTION &&
               !(type->kind == C_RECORD && !type->record->complete) &&
               !(type->kind == C_ARRAY && !type->count) &&
               strncmp(v->name, "__builtin", 9) && strncmp(v->name, "__ziran", 7)) {
      type_layout(r, out, type, v->name);
    } else if (v->storage < 3 && type->kind != C_FUNCTION &&
               !(type->kind == C_ARRAY && !type->count) &&
               !(type->kind == C_RECORD && !type->record->complete)) {
      fprintf(out, "_Static_assert(sizeof(%s) == %zu, \"%s\");\n", v->name,
              c99_sizeof(c, type), v->name);
    }
  }
  source_free(&made->frontend.arena);
  free(made);
}
