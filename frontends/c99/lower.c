#include "c99.h"
#include "link_scan.h"
#include "scope_lookup.h"
#include "../../codegen/emit.h"
#include "../../../zx/numeric_views.h"
#include "../../../zx/opcodes.h"
#include "../../../zx/ops01.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Lowering for the portable C99 target. Every function becomes typed ZX
 * code over the runtime's linear memory: integers and floats live in typed
 * registers, a pointer is an i32 byte offset and an aggregate value is the
 * address of its first byte. zx_value and function values stay dynamic. The
 * same image runs on the native interpreter, native code and the browser
 * engine; unsupported constructs fail with exact locations. */

enum {
  BIN_ADD = 0,
  BIN_SUB = 1,
  BIN_MUL = 2,
  BIN_DIV = 3,
  BIN_MOD = 4,
  BIN_POW = 5,
  BIN_EQ = 6,
  BIN_NE = 7,
  BIN_LT = 8,
  BIN_LE = 9,
  BIN_GT = 10,
  BIN_GE = 11,
  BIN_BAND = 12,
  BIN_BOR = 13,
  BIN_BXOR = 14,
  BIN_SHL = 15,
  BIN_ASHR = 16,
  BIN_LSHR = 17
};

enum { UNARY_NOT = 0, UNARY_NEG = 1, UNARY_POS = 2, UNARY_COMPLEMENT = 3 };

/* Only images with nonlocal jumps use the shared jump slots: the frame, activation,
 * site and value of a jump, the word that is 1 while one is pending, and the number of
 * activations that could be jumped to. All are words, so functions stay typed. The
 * result slots carry the later fields of a small record from a return to its call. The
 * linker removes unused slots. */
enum {
  SLOT_STATIC_BLOCK,
  SLOT_JUMP_FRAME,
  SLOT_JUMP_CALL,
  SLOT_JUMP_SITE,
  SLOT_JUMP_VALUE,
  SLOT_JUMPING,
  SLOT_JUMP_CALLS,
  SLOT_RESULT,
  SLOT_HELPERS = SLOT_RESULT + 3
};

/* Dynamic helpers in the image: bind and partial create closures over the
 * callback and forward bodies. */
enum {
  HELPER_VALUE_BIND,
  HELPER_VALUE_CALLBACK,
  HELPER_VALUE_PARTIAL,
  HELPER_VALUE_FORWARD,
  HELPER_BIND_METHOD,
  HELPER_METHOD,
  HELPER_NUMBER, /* the number of any other value, for __zxv_as_number */
  HELPER_ORDER,  /* the order of values of two kinds, for __zxv_less_equal */
  HELPER_COUNT
};

/* Each factory is followed by the closure body it constructs. Reserve only
 * reachable pairs in the shared function table and module slots. */
static int closure_helper(const char *name) {
  if (!strcmp(name, "__zxv_bind")) {
    return HELPER_VALUE_BIND;
  }
  if (!strcmp(name, "__zxv_partial")) {
    return HELPER_VALUE_PARTIAL;
  }
  if (!strcmp(name, "__zxv_bind_method")) {
    return HELPER_BIND_METHOD;
  }
  return -1;
}

static uint32_t helper_offset(const C99 *c, int helper) {
  uint32_t offset = 0;
  for (int i = 0; i < helper; i++) {
    offset += (c->helper_mask >> i) & 1u;
  }
  return offset;
}

static const char *const helper_names[HELPER_COUNT] = {
    "__c_value_bind",  "__c_value_callback", "__c_value_partial", "__c_value_forward",
    "__c_bind_method", "<lambda>",           "__c_number",        "__c_order"};

typedef struct {
  uint32_t *data;
  size_t count, capacity;
} CWords;

static void words_push(CWords *w, uint32_t value) {
  if (w->count == w->capacity) {
    w->capacity = w->capacity ? w->capacity * 2 : 8;
    w->data = realloc(w->data, w->capacity * sizeof *w->data);
    if (!w->data) {
      zx_error("out of memory");
    }
  }
  w->data[w->count++] = value;
}

/* Whether MODULE belongs to the program and not to a package it uses. */
static int own_module(Frontend *f, const SourceModule *module) {
  const ZxProgram *p = &f->runtime->program;
  char *id = zx_to_utf8(f->runtime, p->strings[p->modules[module->index].id]);
  int package = !strncmp(id, "package://", 10);
  free(id);
  return !package;
}

static void words_free(CWords *w) {
  free(w->data);
  w->data = NULL;
  w->count = w->capacity = 0;
}

/* Static data entries: initialized variables and string literals laid out in
 * the unit's static area of linear memory with C alignment. */
typedef struct CStatic CStatic;

typedef struct CStaticRef CStaticRef;

struct CStaticRef {
  CStatic *entry;
  CStaticRef *next;
};

struct CStatic {
  CVar *var; /* NULL for string literals */
  CExpr *init;
  size_t offset;
  const char *text;
  size_t length;
  size_t unit;
  uint32_t literal_hash;
  int used;             /* a string literal whose address some code takes */
  CStaticRef *literals; /* strings addressed by a removable const table */
  CStaticRef *owners;   /* initializers that reference this literal */
  uint32_t first, end;  /* removable table initialization */
  CWords users;         /* lowered functions that take this literal's address */
  CStatic *next;
};

typedef struct {
  Frontend *frontend;
  SourceModule *module;
  C99 *c;
  ZxProgram *program;
  ZxModule *zm;
  CStatic *statics, *statics_tail;
  CStatic **literal_slots;
  size_t literal_count, literal_capacity;
  size_t static_bytes;
  CStatic *static_owner; /* object whose initializer is being scanned */
  uint32_t slots;        /* one static slot plus helpers plus functions */
  uint32_t shared_module;
  int nonlocal_jumps;
  int data_startup;
  int own; /* A module of the program, not of a package it uses. */
  CFn *exit_handlers;
  C99 *view_unit, *page_unit;
  C99 *alt_unit;
} CModule;

typedef struct CLoopCtx CLoopCtx;

typedef struct {
  uint64_t bits;
  CStmt *label;
  size_t order;
  uint32_t branch, span;
} CCase;

struct CLoopCtx {
  CLoopCtx *parent;
  CWords breaks, continues;
  CCase *cases;
  CType *switch_type;
  size_t case_count, case_capacity;
  int has_default;
  uint32_t default_position;
  int is_switch;
};

typedef struct CLabelNode CLabelNode;

struct CLabelNode {
  const char *name;
  const char *file;
  size_t line;
  uint32_t at;
  CLabelNode *next;
};

typedef struct Emit Emit;

typedef struct CInline CInline;

struct Emit {
  CodeBuffer code;
  Frontend *frontend;
  SourceModule *module;
  CModule *m;
  CFn *fn;
  ZxFunction *out; /* The function table is reserved before emission. */
  uint32_t index, registers, reserved, peak;
  uint32_t scalar_call, scratch_start;
  uint32_t number_call, forward_at;
  size_t line;
  CLoopCtx *loops;
  CLoopCtx *switch_ctx;
  CInline *inlined; /* The functions that are being lowered into this one. */
  CLabelNode *labels, *gotos;
  uint32_t frame;
  CWords unwind, continuations;
  /* Linear memory: the static base and frame registers, the aggregate
     result address and the frame size, all defined by the prologue. */
  uint32_t static_reg, frame_reg, sret_reg;
  uint32_t record_at; /* Where the next call or literal builds its record, or 0. */
  size_t frame_bytes;
  /* For frame_fields.h: the offset, the size and the parameter plus 1 of each automatic
     object, its type, and each call with the size of the record that it returns. */
  CWords objects, record_calls;
  CType **object_types;
  int static_used;
  CStatic *initializing_table;
  uint32_t bind_slot; /* one renewable scratch cell, stored as slot + 1 */
};

static void *resize_array(void *p, size_t count, size_t size) {
  p = realloc(p, (count ? count : 1) * size);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

static uint32_t emit_words(Emit *e, uint32_t op, const uint32_t *args, size_t count) {
  return append_instruction(&e->code, e->out, op, args, count, 0, 0);
}

#define EMIT(e, op, ...)                                                               \
  emit_words(e, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                 \
             sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t fresh(Emit *e) {
  uint32_t reg = e->registers++;
  if (e->registers > e->peak) {
    e->peak = e->registers;
  }
  return reg;
}

static uint32_t temporary(Emit *e, uint32_t op, const uint32_t *args, size_t count) {
  uint32_t reg = fresh(e);
  append_instruction(&e->code, e->out, op, args, count, 1, reg);
  return reg;
}

#define TEMP(e, op, ...)                                                               \
  temporary(e, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                  \
            sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t here(Emit *e) {
  return e->out->length;
}

static void patch(Emit *e, uint32_t instruction, uint32_t operand, uint32_t target) {
  e->out->code[instruction].args[operand] = target;
}

static uint32_t jump(Emit *e) {
  return EMIT(e, JUMP, 0);
}

static void move(Emit *e, uint32_t target, uint32_t value) {
  EMIT(e, MOVE, target, value);
}

static uint32_t number(Emit *e, double value) {
  uint32_t words[2];
  number_words(value, words);
  return TEMP(e, NUMBER, words[0], words[1]);
}

static int shared_value_entry(const CFn *fn);

static uint32_t undefined_value(Emit *e) {
  return temporary(e, ZX_OP_UNDEFINED, NULL, 0);
}

static uint32_t string_index(Emit *e, const char *text, size_t length) {
  uint16_t *units = resize_array(NULL, length, sizeof *units);
  for (size_t i = 0; i < length; i++) {
    units[i] = (unsigned char)text[i];
  }
  uint32_t index = frontend_units(e->frontend, units, length);
  free(units);
  return index;
}

/* A NUL ends the C string even if the literal contains trailing bytes. */
static int ascii_literal(const char *text, size_t size, size_t *length) {
  size_t n = 0;
  while (n < size && text[n]) {
    if ((unsigned char)text[n] >= 128) {
      return 0;
    }
    n++;
  }
  *length = n;
  return 1;
}

/* Named static artwork and keys can use the same ZX string as a literal.
 * A const pointer can still point into mutable storage. Only fold the array
 * itself, with nonvolatile elements and a terminator inside its extent. */
static const char *constant_ascii(CExpr *arg, size_t *length) {
  CExpr *literal = arg;
  size_t capacity = SIZE_MAX;
  if (arg->kind == CX_NAME) {
    CVar *var = (CVar *)arg->cast;
    CType *type = var->type;
    if (var->storage != 1 || !var->init || type->kind != C_ARRAY ||
        type->base->qualifiers != C_QUAL_CONST) {
      return NULL;
    }
    literal = c99_string_initializer(type, var->init);
    capacity = type->count;
  }
  if (!literal || literal->kind != CX_STRING || c99_width(literal->type->base) != 1 ||
      !ascii_literal(literal->text, literal->length, length) || *length >= capacity) {
    return NULL;
  }
  return literal->text;
}

static uint32_t name_index(Emit *e, const char *text) {
  return string_index(e, text, strlen(text));
}

/* Keep C bytes distinct from UTF-8 decoding, including embedded zeroes. */
static uint32_t byte_string(Emit *e, const char *bytes, size_t length, size_t padding) {
  size_t count = length + padding;
  uint16_t *units = resize_array(NULL, count, sizeof *units);
  for (size_t i = 0; i < length; i++) {
    units[i] = (unsigned char)bytes[i];
  }
  for (size_t i = length; i < count; i++) {
    units[i] = 0;
  }
  uint32_t index = frontend_units(e->frontend, units, count);
  free(units);
  return TEMP(e, STRING, index);
}

/* Forward declarations for lowering helpers referenced before definition. */
static uint32_t branch_select(Emit *e, uint32_t condition);

/* C labels have function scope, including labels in sibling or nested
 * blocks. This frontend requires constant bounds for automatic arrays, so
 * there are no variably modified declarations to cross. */
static void resolve_gotos(Emit *e) {
  for (CLabelNode *g = e->gotos; g; g = g->next) {
    CLabelNode *target = NULL;
    for (CLabelNode *l = e->labels; l; l = l->next) {
      if (!strcmp(l->name, g->name)) {
        target = l;
        break;
      }
    }
    if (!target) {
      c99_error(e->m->c, g->line, g->file, "no visible label '%s' for goto", g->name);
    }
    patch(e, g->at, 0, target->at);
  }
}

/* Canonical integer normalization on tagged doubles. */

static uint32_t const32(Emit *e, double value) {
  return number(e, value);
}

static uint32_t float_round(Emit *e, uint32_t v) {
  /* C component narrowing is a typed conversion, not a boxed Math call. */
  uint32_t value = TEMP(e, TYPED_UNBOX, ZX01_F64, v);
  uint32_t narrowed = TEMP(e, TYPED_CONVERT, 8, ZX01_F64, ZX01_F32, value);
  return TEMP(e, TYPED_CONVERT, 7, ZX01_F32, ZX01_F64, narrowed);
}

/* Static layout: one area per unit holding statics and string literals with
 * C alignment. */

/* Keep insertion order and static addresses independent of the lookup index.
 * Both the prescan and lowering intern the same length-delimited C bytes. */
static void grow_literals(CModule *m) {
  size_t capacity = m->literal_capacity ? 2 * m->literal_capacity : 64;
  if (capacity <= m->literal_capacity ||
      capacity > SIZE_MAX / sizeof *m->literal_slots) {
    zx_error("too many C string literals");
  }
  CStatic **slots = calloc(capacity, sizeof *slots);
  if (!slots) {
    zx_error("out of memory");
  }
  for (size_t i = 0; i < m->literal_capacity; i++) {
    CStatic *s = m->literal_slots[i];
    if (s) {
      size_t at = s->literal_hash & (capacity - 1);
      while (slots[at]) {
        at = (at + 1) & (capacity - 1);
      }
      slots[at] = s;
    }
  }
  free(m->literal_slots);
  m->literal_slots = slots;
  m->literal_capacity = capacity;
}

static CStatic *static_intern_string(CModule *m, CExpr *literal) {
  const char *text = literal->text;
  size_t length = literal->length, align = c99_width(literal->type->base);
  uint32_t hash = 2166136261u ^ (uint32_t)align;
  for (size_t i = 0; i < length; i++) {
    hash = (hash ^ (unsigned char)text[i]) * 16777619u;
  }
  if (m->literal_count >= m->literal_capacity / 2) {
    grow_literals(m);
  }
  size_t at = hash & (m->literal_capacity - 1);
  while (m->literal_slots[at]) {
    CStatic *s = m->literal_slots[at];
    if (s->literal_hash == hash && s->unit == align && s->length == length &&
        !memcmp(s->text, text, length)) {
      return s;
    }
    at = (at + 1) & (m->literal_capacity - 1);
  }
  CStatic *s = source_alloc(&m->frontend->arena, sizeof *s);
  m->literal_slots[at] = s;
  m->literal_count++;
  s->literal_hash = hash;
  s->text = text;
  s->length = length;
  s->unit = align;
  s->offset = (m->static_bytes + align - 1) / align * align;
  m->static_bytes = s->offset + length + align; /* trailing NUL */
  if (m->statics_tail) {
    m->statics_tail->next = s;
  } else {
    m->statics = s;
  }
  m->statics_tail = s;
  return s;
}

static size_t static_place_var(C99 *c, size_t bytes, CVar *var) {
  CType *element = var->type;
  while (element->kind == C_ARRAY) {
    element = element->base;
  }
  if (element->kind == C_RECORD && !element->record->complete) {
    c99_error(c, var->line, var->file, "object '%s' has incomplete type", var->name);
  }
  size_t size = c99_sizeof(c, var->type);
  size_t align = c99_align(var->type);
  size_t offset = (bytes + align - 1) / align * align;
  if (offset > INT_MAX || size > INT_MAX - offset) {
    c99_error(c, var->line, var->file,
              "static storage exceeds the portable address range");
  }
  var->slot = (int)offset;
  return offset + size;
}

static void static_register_var(CModule *m, CVar *var, CExpr *init) {
  if (var->static_entry) {
    var->static_entry->init = init;
    return;
  }
  if (var->slot < 0) {
    m->static_bytes = static_place_var(m->c, m->static_bytes, var);
  }
  CStatic *s = source_alloc(&m->frontend->arena, sizeof *s);
  s->var = var;
  var->static_entry = s;
  s->init = init;
  s->offset = (size_t)var->slot;
  if (m->statics_tail) {
    m->statics_tail->next = s;
  } else {
    m->statics = s;
  }
  m->statics_tail = s;
}

/* Pre-scan static locals and string literals before lowering any body. */
static void prescan_expr(CModule *m, CExpr *e);

/* Static data is filled after the literals it points to, so their bytes are
 * needed before any code that takes the addresses has been lowered. */
static void prescan_object(CModule *m, CType *type, CExpr *init) {
  /* An array initialized from a string owns the bytes directly. Only pointer
   * expressions need separately addressable storage for the literal. */
  if (!init || c99_string_initializer(type, init)) {
    return;
  }
  if (type->kind == C_ARRAY && type->base->kind == C_ARRAY &&
      init->kind == CX_INITIALIZER) {
    for (CExpr *item = init->args; item; item = item->next) {
      prescan_object(m, type->base, item);
    }
    return;
  }
  prescan_expr(m, init);
}

static void prescan_static_data(CModule *m, CVar *var) {
  m->static_owner = var->static_entry;
  prescan_object(m, var->type, var->init);
  m->static_owner = NULL;
}

/* Put shared strings after private ones within each contiguous byte run.
 * This keeps a few shared names from splitting a large table into hundreds
 * of data instructions. No object, wide string or alignment gap moves. */
static void group_static_strings(CModule *m) {
  CStatic **link = &m->statics;
  while (*link) {
    CStatic *s = *link;
    if (s->var || !s->owners || s->unit != 1) {
      link = &s->next;
      continue;
    }
    size_t offset = s->offset, end = offset;
    CStatic *shared = NULL, **tail = &shared;
    while (s && !s->var && s->owners && s->unit == 1 && s->offset == end) {
      CStatic *next = s->next;
      end += s->length + 1;
      if (s->owners->next) {
        *tail = s;
        tail = &s->next;
      } else {
        s->offset = offset;
        offset += s->length + 1;
        *link = s;
        link = &s->next;
      }
      s = next;
    }
    *tail = NULL;
    while (shared) {
      shared->offset = offset;
      offset += shared->length + 1;
      *link = shared;
      link = &shared->next;
      if (!s && !*link) {
        m->statics_tail = shared;
      }
      shared = *link;
    }
    *link = s;
  }
}

static void prescan_stmt(CModule *m, CStmt *s) {
  if (!s) {
    return;
  }
  switch (s->kind) {
  case CS_BLOCK:
    for (CStmt *n = s->list; n; n = n->next) {
      prescan_stmt(m, n);
    }
    break;
  case CS_DECL: {
    for (CStmt *n = s->list; n; n = n->next) {
      CVar *var = (CVar *)n->expr;
      if (var && var->storage == 1 && var->type->kind != C_FUNCTION) {
        static_register_var(m, var, var->init);
        prescan_static_data(m, var);
      } else if (var) {
        prescan_expr(m, var->init);
      }
    }
    break;
  }
  case CS_EXPR:
  case CS_RETURN:
    prescan_expr(m, s->expr);
    break;
  case CS_IF:
  case CS_WHILE:
  case CS_DO:
  case CS_SWITCH:
    prescan_expr(m, s->expr);
    prescan_stmt(m, s->body);
    prescan_stmt(m, s->else_body);
    break;
  case CS_FOR:
    if (s->list) {
      prescan_stmt(m, s->list);
    }
    prescan_expr(m, s->expr);
    if (s->else_body) {
      prescan_expr(m, s->else_body->expr);
    }
    prescan_stmt(m, s->body);
    break;
  case CS_LABEL:
  case CS_CASE:
  case CS_DEFAULT:
    prescan_stmt(m, s->body);
    break;
  default:
    break;
  }
}

static void prescan_expr(CModule *m, CExpr *e) {
  if (!e) {
    return;
  }
  if (e->kind == CX_CALL && e->a && e->a->kind == CX_NAME) {
    /* The name is the direct callee. Its arguments can still take addresses. */
    for (CExpr *arg = e->args; arg; arg = arg->next) {
      prescan_expr(m, arg);
    }
    return;
  }
  if (e->kind == CX_NAME) {
    return;
  }
  switch (e->kind) {
  case CX_STRING: {
    CStatic *literal = static_intern_string(m, e);
    if (m->static_owner) {
      literal->used = 1;
      /* Each initializer is visited once. Repeated references within it
         therefore need only one entry, in declaration order. */
      if (!literal->owners || literal->owners->entry != m->static_owner) {
        CStaticRef *owner = source_alloc(&m->frontend->arena, sizeof *owner);
        *owner = (CStaticRef){m->static_owner, literal->owners};
        literal->owners = owner;
      }
    }
    return;
  }
  case CX_INT:
  case CX_FLOAT:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return;
  case CX_COMPOUND:
    prescan_expr(m, e->b);
    return;
  case CX_INITIALIZER:
    for (CExpr *item = e->args; item; item = item->next) {
      prescan_expr(m, item);
    }
    return;
  case CX_DESIGNATED:
    prescan_expr(m, e->c);
    return;
  case CX_MEMBER:
    prescan_expr(m, e->a);
    return;
  default:
    prescan_expr(m, e->a);
    prescan_expr(m, e->b);
    prescan_expr(m, e->c);
    for (CExpr *arg = e->args; arg; arg = arg->next) {
      prescan_expr(m, arg);
    }
    return;
  }
}

static uint32_t expression(Emit *e, CExpr *expr);
static void statement(Emit *e, CStmt *stmt);

static uint32_t helper_call(Emit *e, int helper, uint32_t *args, size_t count) {
  uint32_t closure = TEMP(e, GLOBAL_GET, (uint32_t)e->m->module->index,
                          SLOT_HELPERS + helper_offset(e->m->c, helper));
  CWords all = {0};
  uint32_t result = fresh(e);
  words_push(&all, result);
  words_push(&all, closure);
  for (size_t i = 0; i < count; i++) {
    words_push(&all, args[i]);
  }
  uint32_t at = emit_words(e, ZX_OP_CALL, all.data, all.count);
  (void)at;
  words_free(&all);
  return result;
}

static int function_pointer(CType *type);

/* Subscripts and -> can follow a pointer stored in another object. Array
 * decay changes the expression type, so consult the declared storage to
 * distinguish an inline array from a pointer that needs to be read. */

static int function_pointer(CType *type) {
  return type->kind == C_FUNCTION ||
         (type->kind == C_POINTER && type->base->kind == C_FUNCTION);
}

/* Complex values are immutable register pairs. Addressable objects store
 * the two components in the same layout as an array of two real values. */
static uint32_t complex_value(Emit *e, CType *type, uint32_t real, uint32_t imag) {
  if (c99_is_imaginary(type)) {
    real = number(e, 0.0);
  }
  if (c99_component_type(type)->kind == C_FLOAT) {
    real = float_round(e, real);
    imag = float_round(e, imag);
  }
  uint32_t parts[] = {name_index(e, "real"), real, name_index(e, "imag"), imag};
  return temporary(e, ZX_OP_OBJECT, parts, 4);
}

static uint32_t component(Emit *e, uint32_t value, const char *key) {
  return TEMP(e, GET, value, TEMP(e, STRING, name_index(e, key)));
}

/* Bit-fields share a little-endian storage unit. Keep loads and read/modify/
 * writes here so assignments, increments and initializers obey one rule. */
static CMember *bit_member(CExpr *expr) {
  return expr->kind == CX_MEMBER && ((CMember *)expr->b)->bit_field ? (CMember *)expr->b
                                                                    : NULL;
}

static CType *bit_storage(CMember *member) {
  size_t bytes = c99_width(member->type);
  return c99_int_type(bytes == 1 ? C_UCHAR : bytes == 2 ? C_USHORT : C_UINT);
}

/* ---------- truth values, null pointers and pointer arithmetic ---------- */

/* Materializes NUMBER 1 or 0 from a boolean-valued register. Comparisons and
 * branches never rely on zx_truth for numbers, so NaN cannot leak a wrong
 * condition value into C code. */
static uint32_t branch_select(Emit *e, uint32_t condition) {
  uint32_t result = fresh(e);
  move(e, result, const32(e, 0.0));
  uint32_t at = EMIT(e, BRANCH, condition, 0);
  move(e, result, const32(e, 1.0));
  patch(e, at, 1, here(e));
  return result;
}

/* ---------- variables ---------- */

/* Aggregates and variables whose address is taken live in linear memory;
 * other scalars live in a register. */
static int variable_memory(CVar *var) {
  return var->type->kind == C_RECORD || var->type->kind == C_ARRAY ||
         var->address_taken || (!var->storage && var->slot >= 0);
}

/* C files of a program share library state such as errno, and all follow
 * nonlocal jumps once one uses them. A shared file does neither, so that it
 * compiles alike beside any other file. */
static int separate_files(const C99 *a, const C99 *b) {
  return a != b && (frontend_shared_file(a->frontend, (uint32_t)a->module->index) ||
                    frontend_shared_file(b->frontend, (uint32_t)b->module->index));
}

/* The module whose slot holds a pending jump for UNIT and the files it shares
 * library state with, or -1 when none of them jumps. */
static int64_t jump_module(const Frontend *f, const C99 *unit) {
  int64_t first = -1;
  int jumps = 0;
  for (SourceModule *other = f->modules; other; other = other->next) {
    const C99 *file = other->c99;
    if (!file || separate_files(unit, file)) {
      continue;
    }
    if (first < 0 || other->index < first) {
      first = other->index;
    }
    for (CVar *v = file->file_scope->vars; v && !jumps; v = v->next) {
      jumps = !strcmp(v->name, "__zxv_c_setjmp");
    }
  }
  return jumps ? first : -1;
}

static void link_data(C99 *c, CVar *var) {
  CVar *definition = var->defined ? var : NULL;
  int library_state = definition && !strncmp(var->name, "__", 2);
  for (SourceModule *module = c->frontend->modules; module; module = module->next) {
    C99 *unit = module->c99;
    if (!unit || unit == c || (library_state && separate_files(c, unit))) {
      continue;
    }
    CVar *other = scope_var(unit, unit->file_scope, var->name);
    if (other && other->storage == 2) {
      if (!c99_compatible_type(var->type, other->type, 0)) {
        c99_error(c, var->line, var->file, "incompatible declaration of '%s' in %s",
                  var->name, module->path);
      }
      if (other->defined) {
        /* Header declarations such as errno share one tentative object. A
         * definition with an initializer always wins, independent of order. */
        if (definition && definition->init && other->init) {
          c99_error(c, other->line, other->file,
                    "multiple definitions of '%s' (also defined in %s)", var->name,
                    definition->unit->module->path);
        }
        if (!definition || other->init ||
            (!definition->init && module->index < definition->unit->module->index)) {
          definition = other;
        }
      }
    }
  }
  var->definition = definition;
}

typedef struct {
  CFn *fn;
  SourceModule *module;
} LinkEntry;

struct CLinkIndex {
  LinkScan scan;
  size_t count;
  uint32_t *keys;
  size_t *heads, *next, mask;
  LinkEntry *entries;
};

static uint32_t link_key(const char *name) {
  uint32_t key = 2166136261u;
  while (*name) {
    key = (key ^ (unsigned char)*name++) * 16777619u;
  }
  return key;
}

/* Parsing is complete before preparation. Keep the original module and
 * declaration order for diagnostics. Later reachability passes may clear
 * defined, so always recheck it when consuming an entry. */
static struct CLinkIndex *index_functions(C99 *c, int local) {
  Arena *arena = &c->frontend->arena;
  SourceModule *first = local ? c->module : c->frontend->modules;
  SourceModule *end = local ? first->next : NULL;
  struct CLinkIndex *index = source_alloc(arena, sizeof *index);
  index->scan = link_scanner();
  size_t count = 0;
  for (SourceModule *m = first; m != end; m = m->next) {
    C99 *unit = m->c99;
    if (unit) {
      if (local) {
        unit->local_functions = index;
      } else {
        unit->link_index = index;
      }
      for (CFn *fn = unit->functions; fn; fn = fn->next) {
        count += fn->defined && (local || !fn->is_static);
      }
    }
  }
  index->keys = source_alloc(arena, count * sizeof *index->keys);
  index->entries = source_alloc(arena, count * sizeof *index->entries);
  for (SourceModule *m = first; m != end; m = m->next) {
    C99 *unit = m->c99;
    if (!unit) {
      continue;
    }
    for (CFn *fn = unit->functions; fn; fn = fn->next) {
      if (fn->defined && (local || !fn->is_static)) {
        size_t i = index->count++;
        index->keys[i] = link_key(fn->name);
        index->entries[i] = (LinkEntry){fn, m};
      }
    }
  }
  /* A linear scan is cheap for small units. For large inputs, visit only
   * the matching bucket. Build chains backwards to retain diagnostic order.
   * Stored indices are one-based, so the arena's zero fill is the sentinel. */
  if (count >= 64) {
    size_t buckets = 32;
    while (buckets < count / 2) {
      buckets *= 2;
    }
    index->mask = buckets - 1;
    index->heads = source_alloc(arena, buckets * sizeof *index->heads);
    index->next = source_alloc(arena, count * sizeof *index->next);
    for (size_t n = count; n; n--) {
      size_t bucket = index->keys[n - 1] & index->mask;
      index->next[n - 1] = index->heads[bucket];
      index->heads[bucket] = n;
    }
  }
  return index;
}

static size_t next_function(struct CLinkIndex *index, size_t i, uint32_t key,
                            const char *name) {
  if (index->heads) {
    size_t n = i ? index->next[i - 1] : index->heads[key & index->mask];
    for (; n; n = index->next[n - 1]) {
      CFn *fn = index->entries[n - 1].fn;
      if (index->keys[n - 1] == key && fn->defined && !strcmp(fn->name, name)) {
        return n - 1;
      }
    }
    return index->count;
  }
  while (i < index->count) {
    i += index->scan(index->keys + i, index->count - i, key);
    if (i == index->count) {
      break;
    }
    CFn *fn = index->entries[i].fn;
    if (fn->defined && !strcmp(fn->name, name)) {
      break;
    }
    i++;
  }
  return i;
}

static CFn *linked_function(C99 *c, const char *name, CType *type,
                            SourceModule **owner) {
  CFn *found = NULL;
  struct CLinkIndex *index = c->link_index ? c->link_index : index_functions(c, 0);
  uint32_t key = link_key(name);
  for (size_t i = next_function(index, 0, key, name); i < index->count;
       i = next_function(index, i + 1, key, name)) {
    CFn *fn = index->entries[i].fn;
    if (found) {
      c99_error(c, fn->line, fn->file,
                "multiple definitions of '%s' (also defined in %s)", name, found->file);
    }
    if (!c99_compatible_type(type, fn->type, 0)) {
      c99_error(c, fn->line, fn->file, "incompatible declaration of '%s' in %s", name,
                c->module->path);
    }
    found = fn;
    if (owner) {
      *owner = index->entries[i].module;
    }
  }
  return found;
}

static uint32_t complex_binary(Emit *e, int op, uint32_t a, uint32_t b, CType *type) {
  uint32_t x = component(e, a, "real"), y = component(e, a, "imag");
  uint32_t u = component(e, b, "real"), v = component(e, b, "imag");
  uint32_t real, imag;
  if (op == C_TOK_EQUAL || op == C_TOK_NOT_EQUAL) {
    unsigned compare = op == C_TOK_EQUAL ? BIN_EQ : BIN_NE;
    real = branch_select(e, TEMP(e, ARITH, compare, x, u));
    imag = branch_select(e, TEMP(e, ARITH, compare, y, v));
    return TEMP(e, ARITH, op == C_TOK_EQUAL ? BIN_BAND : BIN_BOR, real, imag);
  }
  /* These components are C numbers. Use typed arithmetic rather than the
   * dynamic language operator/coercion path. */
  x = TEMP(e, TYPED_UNBOX, ZX01_F64, x);
  y = TEMP(e, TYPED_UNBOX, ZX01_F64, y);
  u = TEMP(e, TYPED_UNBOX, ZX01_F64, u);
  v = TEMP(e, TYPED_UNBOX, ZX01_F64, v);
  if (op == '+' || op == '-') {
    unsigned operation = op == '+' ? ZX01_ADD : ZX01_SUB;
    real = TEMP(e, TYPED, ZX01_F64, operation, x, u);
    imag = TEMP(e, TYPED, ZX01_F64, operation, y, v);
  } else if (op == '*' || op == '/') {
    if (op == '/') {
      v = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, v, number(e, -1.0));
    }
    uint32_t xu = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, x, u),
             yv = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, y, v);
    uint32_t xv = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, x, v),
             yu = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, y, u);
    real = TEMP(e, TYPED, ZX01_F64, ZX01_SUB, xu, yv);
    imag = TEMP(e, TYPED, ZX01_F64, ZX01_ADD, xv, yu);
    if (op == '/') {
      uint32_t uu = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, u, u),
               vv = TEMP(e, TYPED, ZX01_F64, ZX01_MUL, v, v);
      uint32_t norm = TEMP(e, TYPED, ZX01_F64, ZX01_ADD, uu, vv);
      real = TEMP(e, TYPED, ZX01_F64, ZX01_DIV, real, norm);
      imag = TEMP(e, TYPED, ZX01_F64, ZX01_DIV, imag, norm);
    }
  } else {
    c99_error(e->m->c, 0, e->m->module->path, "invalid complex operator");
  }
  return complex_value(e, type, real, imag);
}

/* A complex value incremented in its real part. */
static uint32_t complex_increment(Emit *e, uint32_t v, CType *type, int up) {
  uint32_t real = component(e, v, "real"), imag = component(e, v, "imag");
  real = TEMP(e, ARITH, up ? BIN_ADD : BIN_SUB, real, const32(e, 1));
  return complex_value(e, type, real, imag);
}

/* ---------- expressions ---------- */

/* Declared library functions lower to memory operations or ZX builtins;
 * unknown externals fail with a precise diagnostic. */
enum {
  SPECIAL_NONE = -1,
  SPECIAL_FABS,
  SPECIAL_FMOD,
  SPECIAL_MEMCPY,
  SPECIAL_MEMMOVE,
  SPECIAL_MEMSET,
  SPECIAL_STRLEN,
  SPECIAL_STRCMP,
  SPECIAL_STRNCMP,
  SPECIAL_ASSERT_FAIL,
  SPECIAL_MALLOC,
  SPECIAL_TRIM,
  SPECIAL_SHA256,
  SPECIAL_LIVE_WORDS,
  SPECIAL_FIBER,
  SPECIAL_FIBER_RESUME,
  SPECIAL_FIBER_YIELD,
  SPECIAL_ALLOCATION_SIZE,
  SPECIAL_CALLOC,
  SPECIAL_REALLOC,
  SPECIAL_FREE,
  SPECIAL_ZX_PRINT,
  SPECIAL_ZX_SERVICE,
  SPECIAL_ZX_VALUE,
  SPECIAL_MATH
};

static int builtin_special(const char *name) {
  if (!strncmp(name, "__zxv_", 6)) {
    return SPECIAL_ZX_VALUE;
  }

  static const struct {
    const char *name;
    int special;
  } table[] = {{"fabs", SPECIAL_FABS},
               {"fmod", SPECIAL_FMOD},
               {"memcpy", SPECIAL_MEMCPY},
               {"memmove", SPECIAL_MEMMOVE},
               {"memset", SPECIAL_MEMSET},
               {"strlen", SPECIAL_STRLEN},
               {"strcmp", SPECIAL_STRCMP},
               {"strncmp", SPECIAL_STRNCMP},
               {"__c_malloc", SPECIAL_MALLOC},
               {"__c_trim", SPECIAL_TRIM},
               {"__c_sha256_blocks", SPECIAL_SHA256},
               {"__c_live_words", SPECIAL_LIVE_WORDS},
               {"__c_fiber", SPECIAL_FIBER},
               {"__c_fiber_resume", SPECIAL_FIBER_RESUME},
               {"__c_fiber_yield", SPECIAL_FIBER_YIELD},
               {"__c_allocation_size", SPECIAL_ALLOCATION_SIZE},
               {"__c_calloc", SPECIAL_CALLOC},
               {"__c_realloc", SPECIAL_REALLOC},
               {"__c_free", SPECIAL_FREE},
               {"zx_print", SPECIAL_ZX_PRINT},
               {"zx_service", SPECIAL_ZX_SERVICE},
               {"__c_assert_fail", SPECIAL_ASSERT_FAIL}};

  for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
    if (!strcmp(table[i].name, name)) {
      return table[i].special;
    }
  }
  return SPECIAL_NONE;
}

static int math_builtin(const char *name) {
  static const struct {
    const char *name;
    int id;
  } table[] = {{"floor", 5},
               {"ceil", 6},
               {"sin", ZX_BUILTIN_SIN},
               {"cos", ZX_BUILTIN_COS},
               {"tan", ZX_BUILTIN_TAN},
               {"asin", ZX_BUILTIN_ASIN},
               {"acos", ZX_BUILTIN_ACOS},
               {"atan", ZX_BUILTIN_ATAN},
               {"atan2", ZX_BUILTIN_ATAN2},
               {"pow", ZX_BUILTIN_POW},
               {"exp", ZX_BUILTIN_EXP},
               {"log", ZX_BUILTIN_LOG},
               {"log2", ZX_BUILTIN_LOG2},
               {"log10", ZX_BUILTIN_LOG10},
               {"trunc", 7},
               {"sqrt", 9},
               {"acosh", ZX_BUILTIN_ACOSH},
               {"asinh", ZX_BUILTIN_ASINH},
               {"atanh", ZX_BUILTIN_ATANH},
               {"sinh", ZX_BUILTIN_SINH},
               {"cosh", ZX_BUILTIN_COSH},
               {"tanh", ZX_BUILTIN_TANH},
               {"log1p", ZX_BUILTIN_LOG1P},
               {"expm1", ZX_BUILTIN_EXPM1},

               {"cbrt", ZX_BUILTIN_CBRT},
               {"hypot", ZX_BUILTIN_HYPOT}};

  for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
    if (!strcmp(table[i].name, name)) {
      return table[i].id;
    }
  }
  return -1;
}

/* The functions of one number that ZX has a typed operation for. */
static int float_operation(const char *name) {
  return !strcmp(name, "floor")   ? ZX01_FLOOR
         : !strcmp(name, "ceil")  ? ZX01_CEIL
         : !strcmp(name, "trunc") ? ZX01_TRUNC
         : !strcmp(name, "sqrt")  ? ZX01_SQRT
                                  : 0;
}

static uint32_t call_closure(Emit *e, uint32_t fn, const CWords *args) {
  CWords all = {0};
  uint32_t result = fresh(e);
  words_push(&all, result);
  words_push(&all, fn);
  for (size_t i = 0; i < args->count; i++) {
    words_push(&all, args->data[i]);
  }
  emit_words(e, ZX_OP_CALL, all.data, all.count);
  words_free(&all);
  return result;
}

static CExpr *argument_at(CExpr *args, size_t index) {
  CExpr *item = args;
  while (index-- && item) {
    item = item->next;
  }
  return item;
}

static size_t argument_count(CExpr *args) {
  size_t count = 0;
  for (CExpr *item = args; item; item = item->next) {
    count++;
  }
  return count;
}

/* A C function already lowers to a ZX closure. Only expose signatures that
 * take positional ZX arguments without C conversions or varargs. */
static uint32_t callback_value(Emit *e, CExpr *fn) {
  if (fn->kind != CX_NAME || !function_pointer(fn->type) ||
      ((CVar *)fn->cast)->type->kind != C_FUNCTION) {
    c99_error(e->m->c, fn->line, fn->file, "zxv_callback expects a function name");
  }
  CType *signature = fn->type->base;
  if (signature->variadic ||
      (signature->base->kind != C_VOID && signature->base->kind != C_VALUE &&
       signature->base->kind != C_DOUBLE)) {
    c99_error(e->m->c, fn->line, fn->file,
              "callback '%s' must be non-variadic and return void, double or zx_value",
              fn->text);
  }
  for (size_t i = 0; i < signature->param_count; i++) {
    CType *param = signature->params[i];
    if (param->kind != C_VALUE && param->kind != C_DOUBLE) {
      c99_error(e->m->c, fn->line, fn->file,
                "callback '%s' parameter %zu must be double or zx_value", fn->text,
                i + 1);
    }
  }
  return expression(e, fn);
}

/* Keep conversions local to <zx.h> calls. C assignments, other variadic
 * calls and the explicit <ziran_value.h> interface retain their types. */
static uint32_t linear_argument_value(Emit *e, CExpr *item);

static uint32_t value_argument(Emit *e, CExpr *item) {
  return linear_argument_value(e, item);
}

/* Explicit value identity, calls and storage inspection. */
static int value_machinery(const char *op, unsigned *id) {
  static const struct {
    const char *name;
    unsigned builtin;
  } entries[] = {{"same", ZX_BUILTIN_SAME_VALUE},
                 {"bytes_of", ZX_BUILTIN_BYTES_OF},
                 {"invoke_values", ZX_BUILTIN_INVOKE_VALUES},
                 {"value_id", ZX_BUILTIN_VALUE_ID},
                 {"is_closure", ZX_BUILTIN_IS_CLOSURE},
                 {"call_receiver", ZX_BUILTIN_CALL_WITH_RECEIVER},
                 {"parameter_type", ZX_BUILTIN_PARAMETER_TYPE},
                 {"result_type", ZX_BUILTIN_RESULT_TYPE},
                 {"value_type", ZX_BUILTIN_VALUE_TYPE},
                 {"is_bytes", ZX_BUILTIN_IS_BYTES},
                 {"userdata_state", ZX_BUILTIN_USERDATA_STATE},
                 {"is_accessor", ZX_BUILTIN_IS_ACCESSOR},
                 {"userdata_class", ZX_BUILTIN_USERDATA_CLASS},
                 {"units", ZX_BUILTIN_UNITS},
                 {"append", ZX_BUILTIN_ITEMS_APPEND},
                 {"splice", ZX_BUILTIN_ITEMS_SPLICE},
                 {"range", ZX_BUILTIN_ITEMS_RANGE},
                 {"index", ZX_BUILTIN_ITEMS_FIND},
                 {"own_keys", ZX_BUILTIN_OWN_KEYS},
                 {"property_get", ZX_BUILTIN_PROPERTY_GET},
                 {"property_set", ZX_BUILTIN_PROPERTY_SET},
                 {"property_has", ZX_BUILTIN_PROPERTY_HAS},
                 {"property_keys", ZX_BUILTIN_PROPERTY_KEYS},
                 {"prevent_extensions", ZX_BUILTIN_EXTENSIONS_PREVENT},
                 {"call_this", ZX_BUILTIN_CALL_THIS},
                 {"construct", ZX_BUILTIN_CONSTRUCT},
                 {"is_constructor", ZX_BUILTIN_IS_CONSTRUCTOR},
                 {"exotic_new", ZX_BUILTIN_EXOTIC_NEW},
                 {"exotic_state", ZX_BUILTIN_EXOTIC_STATE},
                 {"exotic_revoke", ZX_BUILTIN_EXOTIC_REVOKE},
                 {"state_set", ZX_BUILTIN_STATE_SET},
                 {"state_new", ZX_BUILTIN_STATE_SET},
                 {"state_get", ZX_BUILTIN_STATE_GET},
                 {"text_hash", ZX_BUILTIN_TEXT_HASH},
                 {"shared_key", ZX_BUILTIN_SYMBOL_FOR},
                 {"table_changes", ZX_BUILTIN_TABLE_CHANGES},
                 {"frame_at", ZX_BUILTIN_FRAME_AT},
                 {"function_info", ZX_BUILTIN_FUNCTION_INFO},
                 {"function_lines", ZX_BUILTIN_FUNCTION_LINES},
                 {"capture_cell", ZX_BUILTIN_CAPTURE},
                 {"join_capture", ZX_BUILTIN_SET_CAPTURE},
                 {"capture", ZX_BUILTIN_CAPTURE},
                 {"set_capture", ZX_BUILTIN_SET_CAPTURE},
                 {"frame_local", ZX_BUILTIN_FRAME_LOCAL},
                 {"set_frame_local", ZX_BUILTIN_SET_FRAME_LOCAL},
                 {"gc_collect", ZX_BUILTIN_GC_COLLECT},
                 {"gc_count", ZX_BUILTIN_GC_COUNT},
                 {"gc_automatic", ZX_BUILTIN_GC_AUTOMATIC},
                 {"fiber_new", ZX_BUILTIN_FIBER_NEW},
                 {"fiber_resume", ZX_BUILTIN_FIBER_RESUME},
                 {"fiber_yield", ZX_BUILTIN_FIBER_YIELD},
                 {"fiber_state", ZX_BUILTIN_FIBER_STATE},
                 {"fiber_current", ZX_BUILTIN_FIBER_CURRENT},
                 {"handle_call", ZX_BUILTIN_HANDLE_CALL},
                 {"awaitable_new", ZX_BUILTIN_AWAITABLE_NEW},
                 {"awaitable_settle", ZX_BUILTIN_AWAITABLE_SETTLE},
                 {"awaitable_react", ZX_BUILTIN_AWAITABLE_REACT},
                 {"awaitable_parent", ZX_BUILTIN_AWAITABLE_PARENT},
                 {"job_enqueue", ZX_BUILTIN_JOB_ENQUEUE},
                 {"task_finish", ZX_BUILTIN_TASK_FINISH},
                 {"error_text", ZX_BUILTIN_ERROR_TEXT},
                 {"boxed_value", ZX_BUILTIN_BOXED_VALUE},
                 {"key_description", ZX_BUILTIN_KEY_DESCRIPTION},
                 {"digits", ZX_BUILTIN_DIGITS},
                 {"pattern_compile", ZX_BUILTIN_PATTERN_COMPILE},
                 {"pattern_match", ZX_BUILTIN_PATTERN_MATCH},
                 {"locale", ZX_BUILTIN_LOCALE},
                 {"kind_parent", ZX_BUILTIN_PROTOTYPE},
                 {"instance", ZX_BUILTIN_INSTANCE},
                 {"kind_methods", ZX_BUILTIN_METHODS}};

  for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) {
    if (!strcmp(op, entries[i].name)) {
      *id = entries[i].builtin;
      return 1;
    }
  }
  return 0;
}

static int constant_word(CExpr *expr, double *value);

/* These operations expose ZX values to portable C without a provider ABI.
 * The opcodes and builtins are shared by the native and browser runners. */
static int intrinsic_call(C99 *c, CExpr *call) {
  if (call->a->kind != CX_NAME) {
    return 0;
  }
  CVar *var = (CVar *)call->a->cast;
  return var->type->kind == C_FUNCTION && !var->function &&
         (var->storage == 1 || !linked_function(c, var->name, var->type, NULL));
}

/* Only compiler intrinsics that construct values qualify. Unknown calls,
 * variable/property reads and conversions that can invoke user code do not.
 * An import is a read of the imported module's slot, so a re-export links
 * the imported value only when something reads the re-exported name. */
static int pure_export_value(C99 *c, CExpr *x) {
  switch (x->kind) {
  case CX_INT:
  case CX_FLOAT:
  case CX_STRING:
    return 1;
  case CX_CAST:
    return c99_is_arithmetic(x->type) && c99_is_arithmetic(x->a->type) &&
           pure_export_value(c, x->a);
  case CX_NAME:
    return ((CVar *)x->cast)->type->kind == C_FUNCTION;
  case CX_CALL: {
    if (!intrinsic_call(c, x)) {
      return 0;
    }
    const char *name = x->a->text;
    if (!strcmp(name, "__zxv_import")) {
      return x->import != NULL;
    }
    if (strcmp(name, "__zxv_callback") && strcmp(name, "__zxv_bind") &&
        strcmp(name, "__zxv_bind_method") && strcmp(name, "__zxv_number") &&
        strcmp(name, "__zxv_boolean") && strcmp(name, "__zxv_undefined") &&
        strcmp(name, "__zxv_null")) {
      return 0;
    }
    for (CExpr *arg = x->args; arg; arg = arg->next) {
      if (!pure_export_value(c, arg)) {
        return 0;
      }
    }
    return 1;
  }
  default:
    return 0;
  }
}

/* The Lua library, when a C file of the program itself may see Lua tables. The
 * SDK's own C modules handle them by name. Before the library has started, no
 * Lua table exists. */
static SourceModule *lua_tables(Emit *e) {
  Frontend *f = e->m->frontend;
  SourceModule *library = f->lua_tables;
  if (!library || library->index >= e->m->module->index) {
    return NULL;
  }
  return own_module(f, e->m->module) ? library : NULL;
}

static uint32_t lua_length(Emit *e, uint32_t object, const CWords *args) {
  SourceModule *library = lua_tables(e);
  uint32_t result = fresh(e);
  uint32_t table = TEMP(e, GLOBAL_GET, (uint32_t)library->index,
                        frontend_find(library->scope, "foreign_table", 0)->slot);
  uint32_t ordinary = EMIT(e, BRANCH, call_closure(e, table, args), 0);
  uint32_t get = TEMP(e, GLOBAL_GET, (uint32_t)library->index,
                      frontend_find(library->scope, "foreign_get", 0)->slot);
  CWords both = {0};
  words_push(&both, object);
  words_push(&both, TEMP(e, STRING, name_index(e, "length")));
  move(e, result, call_closure(e, get, &both));
  words_free(&both);
  uint32_t done = jump(e);
  patch(e, ordinary, 1, here(e));
  move(e, result, call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_LENGTH_OF), args));
  patch(e, done, 0, here(e));
  return result;
}

/* Reads, or with VALUE writes, a property as TypeScript does in such a program. */
static uint32_t property(Emit *e, uint32_t object, uint32_t key, uint32_t value,
                         int write) {
  SourceModule *library = lua_tables(e);
  uint32_t result = fresh(e);
  CWords args = {0};
  words_push(&args, object);
  uint32_t table = TEMP(e, GLOBAL_GET, (uint32_t)library->index,
                        frontend_find(library->scope, "foreign_table", 0)->slot);
  uint32_t ordinary = EMIT(e, BRANCH, call_closure(e, table, &args), 0);
  words_push(&args, key);
  if (write) {
    words_push(&args, value);
  }
  uint32_t access = TEMP(
      e, GLOBAL_GET, (uint32_t)library->index,
      frontend_find(library->scope, write ? "foreign_set" : "foreign_get", 0)->slot);
  move(e, result, call_closure(e, access, &args));
  words_free(&args);
  uint32_t done = jump(e);
  patch(e, ordinary, 1, here(e));
  if (write) {
    EMIT(e, SET, object, key, value);
    move(e, result, undefined_value(e));
  } else {
    EMIT(e, GET, result, object, key);
  }
  patch(e, done, 0, here(e));
  return result;
}

static uint32_t value_intrinsic(Emit *e, CExpr *expr, const char *name) {
  const char *op = name + 6;
  int optional = !strcmp(op, "export_optional");
  if (optional || !strcmp(op, "export") || !strcmp(op, "types") ||
      !strcmp(op, "type_source") || !strcmp(op, "declared_public")) {
    if (!expr->integer || e->fn != e->m->c->initializer) {
      c99_error(e->m->c, expr->line, expr->file,
                "zxv_%s must be a direct statement in zx_module_init", op);
    }
    if (optional || !strcmp(op, "export")) {
      uint32_t first = here(e);
      uint32_t value = expression(e, expr->args->next);
      EMIT(e, GLOBAL_SET, (uint32_t)e->module->index, (uint32_t)expr->integer, value);
      if (optional || pure_export_value(e->m->c, expr->args->next)) {
        SourceInitializer *span = source_alloc(&e->frontend->arena, sizeof *span);
        *span = (SourceInitializer){.function = e->index,
                                    .first = first,
                                    .end = here(e),
                                    .slot = (uint32_t)expr->integer,
                                    .next = e->module->initializers};
        e->module->initializers = span;
      }
    }
    return undefined_value(e);
  }
  if (!strcmp(op, "callback")) {
    CExpr *label = expr->args;
    CExpr *fn = label ? label->next : NULL;
    if (!fn || fn->next || label->kind != CX_STRING) {
      c99_error(e->m->c, expr->line, expr->file,
                "zxv_callback expects a function name");
    }
    return callback_value(e, fn);
  }
  if (!strcmp(op, "bind_receiver")) {
    CExpr *fn = expr->args;
    if (argument_count(expr->args) != 4) {
      c99_error(e->m->c, expr->line, expr->file,
                "zxv_bind_receiver expects a function, a context, a name and a length");
    }
    CWords args = {0};
    words_push(&args, callback_value(e, fn));
    for (CExpr *item = fn->next; item; item = item->next) {
      words_push(&args, value_argument(e, item));
    }
    uint32_t result =
        call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_RECEIVER_FUNCTION), &args);
    words_free(&args);
    return result;
  }
  if (!strcmp(op, "box") || !strcmp(op, "join")) {
    CExpr *item = expr->args ? expr->args->next : NULL;
    int join = !strcmp(op, "join");
    if (!item || (!join && item->next)) {
      c99_error(e->m->c, expr->line, expr->file, "invalid argument count for '%s'", op);
    }
    if (!join) {
      return value_argument(e, item);
    }
    /* Each piece is a C string or a ZX string; JOIN rejects anything else
     * at run time, and a C number never becomes text implicitly. */
    uint32_t result = TEMP(e, STRING, name_index(e, ""));
    uint32_t joiner = TEMP(e, BUILTIN, ZX_BUILTIN_JOIN);
    for (; item; item = item->next) {
      CType *type = item->type;
      if (type->kind != C_VALUE &&
          !(type->kind == C_POINTER && type->base->kind == C_CHAR)) {
        c99_error(e->m->c, item->line, item->file,
                  "zx_join takes C or ZX strings; format numbers explicitly");
      }
      CWords pair = {0};
      words_push(&pair, result);
      words_push(&pair, value_argument(e, item));
      result = call_closure(e, joiner, &pair);
      words_free(&pair);
    }
    return result;
  }
  if (expr->import) {
    if (!strcmp(op, "load")) {
      return undefined_value(e);
    }
    CExpr *key = expr->args->next;
    uint32_t id = string_index(e, key->text, key->length);
    ZxModule *module = &e->m->program->modules[expr->import->index];
    for (uint32_t i = 0; i < module->export_count; i++) {
      if (module->exports[i].name == id) {
        return TEMP(e, GLOBAL_GET, (uint32_t)expr->import->index,
                    module->exports[i].slot);
      }
    }
    c99_error(e->m->c, expr->line, expr->file, "module does not export '%.*s'",
              (int)key->length, key->text);
  }
  int items = !strcmp(op, "items");
  int protect = !strcmp(op, "protect_call");
  int automatic = items || protect || !strcmp(op, "apply") || !strcmp(op, "props");
  int record = !strcmp(op, "record") || !strcmp(op, "props");
  int invoke = protect || !strcmp(op, "invoke") || !strcmp(op, "apply");
  if (invoke || record || items || !strcmp(op, "list")) {
    CWords operands = {0};
    uint32_t result = fresh(e);
    words_push(&operands, result);
    if (protect) {
      words_push(&operands, TEMP(e, BUILTIN, ZX_BUILTIN_PROTECT));
    }
    CExpr *first = items && expr->args ? expr->args->next : expr->args;
    for (CExpr *item = first; item; item = item->next) {
      if (record) {
        if (item->kind != CX_STRING || !item->next) {
          c99_error(e->m->c, expr->line, expr->file,
                    "expected literal key and ZX value");
        }
        uint32_t key = automatic
                           ? frontend_string(e->frontend, item->text, item->length)
                           : string_index(e, item->text, item->length);
        words_push(&operands, key);
        item = item->next;
      }
      if (!automatic && item->type->kind != C_VALUE) {
        c99_error(e->m->c, item->line, item->file, "zxv_%s requires ZX values", op);
      }
      words_push(&operands, automatic ? value_argument(e, item) : expression(e, item));
    }
    emit_words(e,
               invoke   ? ZX_OP_CALL
               : record ? ZX_OP_OBJECT
                        : ZX_OP_ARRAY,
               operands.data, operands.count);
    words_free(&operands);
    return result;
  }

  static const struct {
    const char *name;
    size_t arity;
  } operations[] = {{"number", 1},
                    {"as_number", 1},
                    {"undefined", 0},
                    {"arguments", 0},
                    {"empty_string", 0},
                    {"literal_string", 1},
                    {"null", 0},
                    {"array", 0},
                    {"object", 0},
                    {"get", 2},
                    {"set", 3},
                    {"length", 1},
                    {"concat", 2},
                    {"equal", 2},
                    {"truth", 1},
                    {"boolean", 1},
                    {"is_number", 1},
                    {"is_string", 1},
                    {"is_array", 1},
                    {"char", 1},
                    {"char_code", 2},
                    {"protect", 1},
                    {"handle_call", 2},
                    {"promise_info", 1},
                    {"new_map", 1},
                    {"new_set", 1},
                    {"error", 1},
                    {"type_error", 1},
                    {"range_error", 1},
                    {"task_promise", 0},
                    {"delay", 1},
                    {"async_get", 1},
                    {"async_run", 4},
                    {"promise_with_resolvers", 0},
                    {"define_property", 3},
                    {"delete_property", 2},
                    {"new_bytes", 1},
                    {"new_data_view", 1},
                    {"get_prototype", 1},
                    {"set_prototype", 2},
                    {"throw", 1},
                    {"print", 1},
                    {"call0", 1},
                    {"call1", 2},
                    {"call2", 3},
                    {"call3", 4},
                    {"typeof", 1},
                    {"to_string", 1},
                    {"keys", 1},
                    {"service", 1},
                    {"method0", 2},
                    {"method1", 3},
                    {"method2", 4},
                    {"method3", 5},
                    {"less_equal", 2},
                    {"bind", 2},
                    {"bind_method", 2},
                    {"partial", 2},
                    {"value_service", 1},
                    {"native", 1},
                    {"json_parse_safe", 1},
                    {"json_stringify", 1},
                    {"call", 2},
                    {"now", 0},
                    {"random_id", 0},
                    {"c_stream", 2},
                    {"c_clock", 0},
                    {"c_terminate", 2},
                    {"c_environment", 1},
                    {"c_system", 1},
                    {"complex", 2},
                    {"imag", 1},
                    {"local_time", 1},
                    {"host_locale", 0},
                    {"ui_capabilities", 0},
                    {"viewport", 0},
                    {"bounds", 1},
                    {"focus", 1},
                    {"focus_caret", 2},
                    {"element", 3},
                    {"signal", 1},
                    {"binding", 1},
                    {"same", 2},
                    {"bytes_of", 1},
                    {"invoke_values", 2},
                    {"value_id", 1},
                    {"is_closure", 1},
                    {"call_receiver", 3},
                    {"parameter_type", 2},
                    {"result_type", 1},
                    {"value_type", 1},
                    {"is_bytes", 1},
                    {"userdata_state", 1},
                    {"is_accessor", 1},
                    {"units", 3},
                    {"append", 2},
                    {"splice", 4},
                    {"range", 3},
                    {"index", 3},
                    {"find", 3},
                    {"find_last", 3},
                    {"own_keys", 1},
                    {"property_get", 3},
                    {"property_set", 4},
                    {"property_has", 2},
                    {"property_keys", 1},
                    {"prevent_extensions", 1},
                    {"call_this", 3},
                    {"construct", 3},
                    {"is_constructor", 1},
                    {"boxed_is", 2},
                    {"exotic_new", 4},
                    {"exotic_state", 1},
                    {"exotic_revoke", 1},
                    {"state_set", 4},
                    {"state_new", 5},
                    {"state_get", 2},
                    {"text_hash", 1},
                    {"shared_key", 1},
                    {"kind_parent", 1},
                    {"instance", 2},
                    {"kind_methods", 1},
                    {"builtin", 1},
                    {"integer_add", 2},
                    {"integer_subtract", 2},
                    {"integer_multiply", 2},
                    {"integer_divide", 2},
                    {"integer_remainder", 2},
                    {"integer_power", 2},
                    {"integer_and", 2},
                    {"integer_or", 2},
                    {"integer_xor", 2},
                    {"integer_shift_left", 2},
                    {"integer_shift_right", 2},
                    {"integer_less", 2},
                    {"table_changes", 1},
                    {"userdata_class", 1},
                    {"frame_at", 2},
                    {"function_info", 1},
                    {"function_lines", 1},
                    {"capture_cell", 3},
                    {"join_capture", 4},
                    {"capture", 2},
                    {"set_capture", 3},
                    {"frame_local", 3},
                    {"set_frame_local", 4},
                    {"gc_collect", 0},
                    {"gc_count", 0},
                    {"gc_automatic", 1},
                    {"fiber_new", 1},
                    {"fiber_resume", 2},
                    {"fiber_yield", 1},
                    {"fiber_state", 1},
                    {"fiber_current", 0},
                    {"awaitable_new", 0},
                    {"awaitable_settle", 3},
                    {"awaitable_react", 4},
                    {"awaitable_parent", 1},
                    {"job_enqueue", 2},
                    {"task_finish", 1},
                    {"error_text", 1},
                    {"boxed_value", 1},
                    {"key_description", 1},
                    {"digits", 2},
                    {"pattern_compile", 2},
                    {"pattern_match", 4},
                    {"locale", 2}};

  size_t expected = (size_t)-1;
  for (size_t i = 0; i < sizeof operations / sizeof *operations; i++) {
    if (!strcmp(op, operations[i].name)) {
      expected = operations[i].arity;
      break;
    }
  }
  int method = !strcmp(op, "method");
  unsigned builtin = 0;
  size_t count = argument_count(expr->args);
  if (method ? count < 2 : (expected == (size_t)-1 || count != expected)) {
    c99_error(e->m->c, expr->line, expr->file,
              "invalid ZX value operation '%s' or argument count", op);
  }
  if (!strcmp(op, "builtin")) {
    double id = -1;
    if (!constant_word(expr->args, &id) || id < 0 ||
        !zx_wire_builtin_valid((uint32_t)id)) {
      c99_error(e->m->c, expr->line, expr->file,
                "zxv_builtin takes the constant number of a builtin function");
    }
    return TEMP(e, BUILTIN, (uint32_t)id);
  }
  /* These names are immediate string indices. Building a C pointer object
   * for the literal on every call would leave an unused allocation. */
  int service =
      !strcmp(op, "native") || !strcmp(op, "service") || !strcmp(op, "value_service");
  if (service || !strncmp(op, "method", 6)) {
    CExpr *name = argument_at(expr->args, service ? 0 : 1);
    if (name->kind != CX_STRING) {
      c99_error(e->m->c, expr->line, expr->file,
                "ZX native, service and method names require a string literal");
    }
    uint32_t index = string_index(e, name->text, name->length);
    if (service) {
      return !strcmp(op, "native")          ? TEMP(e, NATIVE, index)
             : !strcmp(op, "value_service") ? TEMP(e, VALUE_SERVICE, index)
                                            : TEMP(e, SERVICE, index);
    }
    CWords operands = {0};
    uint32_t result = fresh(e);
    words_push(&operands, result);
    words_push(&operands, expression(e, expr->args));
    words_push(&operands, index);
    for (CExpr *item = name->next; item; item = item->next) {
      words_push(&operands, method ? value_argument(e, item) : expression(e, item));
    }
    emit_words(e, ZX_OP_METHOD, operands.data, operands.count);
    words_free(&operands);
    return result;
  }
  if (expr->bound_target) {
    CExpr *context = expr->args->next;
    CVar *local = context->kind == CX_NAME ? (CVar *)context->cast : NULL;
    uint32_t slot;
    if (local && local->bound_context && !local->reassigned) {
      slot = local->context_slot;
    } else {
      uint32_t value = expression(e, context);
      if (!e->bind_slot) {
        e->bind_slot = ++e->out->locals;
      }
      slot = e->bind_slot - 1;
      EMIT(e, LOCAL_NEW, slot, value);
    }
    return TEMP(e, CLOSURE, expr->bound_target->bound_entry, TEMP(e, CELL_LOCAL, slot));
  }
  CWords args = {0};
  for (CExpr *item = expr->args; item; item = item->next) {
    words_push(&args, expression(e, item));
  }
  uint32_t a = args.count ? args.data[0] : 0;
  uint32_t b = args.count > 1 ? args.data[1] : 0;
  uint32_t result = 0;
  if (!strcmp(op, "number")) {
    result = a;
  } else if (!strcmp(op, "as_number")) {
    C99 *c = e->m->c;
    result = TEMP(e, UNARY, UNARY_POS, a,
                  c->function_base + helper_offset(c, HELPER_NUMBER));
  } else if (!strcmp(op, "undefined")) {
    result = undefined_value(e);
  } else if (!strcmp(op, "arguments")) {
    uint32_t all = TEMP(e, VARARGS, 0);
    result = TEMP(e, SPREAD_ARRAY, all, TEMP(e, BOOLEAN, 1));
  } else if (!strcmp(op, "literal_string")) {
    result = TEMP(e, GET, a, TEMP(e, STRING, name_index(e, "s")));
  } else if (!strcmp(op, "empty_string")) {
    result = TEMP(e, STRING, name_index(e, ""));
  } else if (!strcmp(op, "null")) {
    result = temporary(e, ZX_OP_NULL, NULL, 0);
  } else if (!strcmp(op, "array")) {
    result = temporary(e, ZX_OP_ARRAY, NULL, 0);
  } else if (!strcmp(op, "object")) {
    result = temporary(e, ZX_OP_OBJECT, NULL, 0);
  } else if (!strcmp(op, "get")) {
    result = lua_tables(e) ? property(e, a, b, 0, 0) : TEMP(e, GET, a, b);
  } else if (!strcmp(op, "set")) {
    if (lua_tables(e)) {
      result = property(e, a, b, args.data[2], 1);
    } else {
      EMIT(e, SET, a, b, args.data[2]);
      result = undefined_value(e);
    }
  } else if (!strcmp(op, "length") && lua_tables(e)) {
    /* A Lua table's length is a property for other languages. Everything else
       keeps the ordinary length. */
    result = lua_length(e, a, &args);
  } else if (!strcmp(op, "length")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_LENGTH_OF), &args);
  } else if (!strcmp(op, "concat")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_JOIN), &args);
  } else if (!strcmp(op, "truth")) {
    result = branch_select(e, a);
  } else if (!strcmp(op, "equal") || !strcmp(op, "less_equal")) {
    C99 *c = e->m->c;
    result = !strcmp(op, "equal")
                 ? TEMP(e, ARITH, BIN_EQ, a, b)
                 : TEMP(e, ARITH, 9, a, b,
                        c->function_base + helper_offset(c, HELPER_ORDER));
    result = branch_select(e, result);
  } else if (!strncmp(op, "integer_", 8)) {
    static const struct {
      const char *name;
      unsigned operation;
    } integers[] = {{"add", 0},         {"subtract", 1},     {"multiply", 2},
                    {"divide", 3},      {"remainder", 4},    {"power", 5},
                    {"and", 12},        {"or", 13},          {"xor", 14},
                    {"shift_left", 15}, {"shift_right", 16}, {"less", 8}};

    size_t i = 0;
    while (strcmp(op + 8, integers[i].name)) {
      i++;
    }
    result = TEMP(e, ARITH, integers[i].operation, a, b);
    if (integers[i].operation == 8) {
      result = branch_select(e, result);
    }
  } else if (!strcmp(op, "boolean")) {
    result = fresh(e);
    move(e, result, TEMP(e, BOOLEAN, 0));
    uint32_t done = EMIT(e, BRANCH, a, 0);
    move(e, result, TEMP(e, BOOLEAN, 1));
    patch(e, done, 1, here(e));
  } else if (!strcmp(op, "is_number") || !strcmp(op, "is_string")) {
    uint32_t kind = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_TYPE_NAME), &args);
    uint32_t expected = TEMP(e, STRING, name_index(e, op + 3));
    result = branch_select(e, TEMP(e, ARITH, BIN_EQ, kind, expected));
  } else if (!strcmp(op, "element") || !strcmp(op, "signal")) {
    /* The neutral view builtins a JSX element and signal() lower to (the
     * "ziran" core scope numbers signal 1; every intrinsic element is 4). */
    result = call_closure(e, TEMP(e, BUILTIN, !strcmp(op, "element") ? 4 : 1), &args);
  } else if (!strcmp(op, "binding")) {
    /* A reactive view value, as for a JSX expression: the first render
     * consumes the initial result; updates call the function again. */
    CWords none = {0};
    words_push(&args, call_closure(e, a, &none));
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_JSX_BINDING), &args);
  } else if (!strcmp(op, "to_string") || !strcmp(op, "keys")) {
    result = call_closure(e, TEMP(e, BUILTIN, !strcmp(op, "keys") ? 21 : 2), &args);
  } else if (!strcmp(op, "new_map") || !strcmp(op, "new_set")) {
    unsigned id = !strcmp(op, "new_map") ? ZX_BUILTIN_MAP : ZX_BUILTIN_SET;
    uint32_t constructor = TEMP(e, BUILTIN, id);
    uint32_t parameters = TEMP(e, ARRAY, a);
    uint32_t construct = TEMP(e, BUILTIN, ZX_BUILTIN_CONSTRUCT);
    result = TEMP(e, CALL, construct, constructor, parameters, constructor);
  } else if (!strcmp(op, "error") || !strcmp(op, "type_error") ||
             !strcmp(op, "range_error")) {
    unsigned id = !strcmp(op, "type_error")    ? ZX_BUILTIN_TYPE_ERROR
                  : !strcmp(op, "range_error") ? ZX_BUILTIN_RANGE_ERROR
                                               : ZX_BUILTIN_ERROR;
    result = call_closure(e, TEMP(e, BUILTIN, id), &args);
  } else if (!strcmp(op, "protect") || !strcmp(op, "promise_info") ||
             !strcmp(op, "task_promise")) {
    unsigned id = !strcmp(op, "protect")        ? ZX_BUILTIN_PROTECT
                  : !strcmp(op, "promise_info") ? ZX_BUILTIN_AWAITABLE_INFO
                                                : ZX_BUILTIN_TASK_AWAITABLE;
    result = call_closure(e, TEMP(e, BUILTIN, id), &args);
  } else if (!strcmp(op, "delay")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_DELAY), &args);
  } else if (!strcmp(op, "async_get") || !strcmp(op, "async_run")) {
    unsigned id =
        !strcmp(op, "async_get") ? ZX_BUILTIN_ASYNC_GET : ZX_BUILTIN_ASYNC_RUN;
    result = call_closure(e, TEMP(e, BUILTIN, id), &args);
  } else if (!strcmp(op, "define_property")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_PROPERTY_DEFINE), &args);
  } else if (!strcmp(op, "delete_property")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_PROPERTY_DELETE), &args);
  } else if (!strcmp(op, "get_prototype")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_GET_PROTOTYPE_OF), &args);
  } else if (!strcmp(op, "set_prototype")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_PARENT_SET), &args);
  } else if (!strcmp(op, "new_bytes") || !strcmp(op, "new_data_view")) {
    uint32_t constructor = TEMP(e, BUILTIN, ZX_BUILTIN_NUMERIC_ARRAY);
    unsigned kind = !strcmp(op, "new_bytes") ? ZX_TA_U8 : ZX_TA_DATA_VIEW;
    uint32_t type = number(e, kind), create = number(e, ZX_TA_NEW);
    result = TEMP(e, CALL, constructor, type, create, a);
  } else if (closure_helper(name) >= 0) {
    result = helper_call(e, closure_helper(name), args.data, args.count);
  } else if (!strcmp(op, "json_parse_safe") || !strcmp(op, "json_stringify")) {
    SourceModule *library = e->m->module->javascript_json;
    const char *name = !strcmp(op, "json_parse_safe") ? "parseSafe" : "stringifyValue";
    Symbol *function = library ? frontend_find(library->scope, name, 0) : NULL;
    if (!library && e->frontend->console_without_json &&
        !strcmp(op, "json_stringify")) {
      /* Only javascript/console goes without JSON, when no console call of the
       * program can format %j. */
      EMIT(e, THROW, TEMP(e, STRING, name_index(e, "%j needs the JSON module")));
      words_free(&args);
      return a;
    }
    if (!function) {
      c99_error(e->m->c, expr->line, expr->file,
                "JSON compatibility entry is not linked");
    }
    result =
        call_closure(e, TEMP(e, GLOBAL_GET, library->index, function->slot), &args);
  } else if (!strcmp(op, "complex")) {
    result = complex_value(e, expr->type, a, b);
  } else if (!strcmp(op, "imag")) {
    result = component(e, a, "imag");
  } else if (!strcmp(op, "c_terminate") || !strcmp(op, "c_environment") ||
             !strcmp(op, "c_system")) {
    unsigned id = !strcmp(op, "c_terminate")     ? ZX_BUILTIN_C_TERMINATE
                  : !strcmp(op, "c_environment") ? ZX_BUILTIN_C_ENVIRONMENT
                                                 : ZX_BUILTIN_C_SYSTEM;
    result = call_closure(e, TEMP(e, BUILTIN, id), &args);
  } else if (!strcmp(op, "c_clock")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_C_CLOCK), &args);
  } else if (!strcmp(op, "c_stream")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_C_STREAM), &args);
  } else if (!strcmp(op, "random_id")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_RANDOM_ID), &args);
  } else if (!strcmp(op, "now") || !strcmp(op, "local_time") ||
             !strcmp(op, "host_locale") || !strcmp(op, "ui_capabilities") ||
             !strcmp(op, "viewport") || !strcmp(op, "bounds") || !strcmp(op, "focus") ||
             !strcmp(op, "focus_caret")) {
    unsigned builtin = !strcmp(op, "host_locale")       ? ZX_BUILTIN_HOST_LOCALE
                       : !strcmp(op, "now")             ? 18
                       : !strcmp(op, "local_time")      ? 25
                       : !strcmp(op, "ui_capabilities") ? ZX_BUILTIN_UI_CAPABILITIES
                       : !strcmp(op, "viewport")        ? 27
                       : !strcmp(op, "bounds")          ? 28
                                                        : ZX_BUILTIN_FOCUS;
    result = call_closure(e, TEMP(e, BUILTIN, builtin), &args);
  } else if (!strcmp(op, "typeof")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_TYPE_NAME), &args);
  } else if (!strcmp(op, "boxed_is")) {
    result =
        branch_select(e, call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_BOXED_IS), &args));
  } else if (!strcmp(op, "is_array")) {
    result =
        branch_select(e, call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_IS_ARRAY), &args));
  } else if (!strcmp(op, "char")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_UNIT_STRING), &args);
  } else if (!strcmp(op, "char_code")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_UNIT_AT), &args);
  } else if (!strcmp(op, "throw")) {
    EMIT(e, THROW, a);
    result = undefined_value(e);
  } else if (!strcmp(op, "print")) {
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_PRINT), &args);
  } else if (!strcmp(op, "call")) {
    /* A dynamic call with the arguments array as the argument vector. */
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_INVOKE_VALUES), &args);
  } else if (!strcmp(op, "find") || !strcmp(op, "find_last")) {
    /* One search builtin; the direction is its last operand. */
    words_push(&args, number(e, !strcmp(op, "find_last")));
    result = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_UNITS_FIND), &args);
  } else if (value_machinery(op, &builtin)) {
    result = call_closure(e, TEMP(e, BUILTIN, builtin), &args);
  } else if (!strncmp(op, "call", 4) && strlen(op) == 5 && op[4] >= '0' &&
             op[4] <= '3') {
    CWords call_args = {.data = args.data + 1, .count = args.count - 1};
    result = call_closure(e, a, &call_args);
  } else {
    c99_error(e->m->c, expr->line, expr->file, "unknown ZX value operation '%s'", op);
  }
  words_free(&args);
  return result;
}

/* A condition consumes truth directly. Only a comparison used as a C value
 * must materialize a numeric 0 or 1. Floating conditions still compare with
 * zero explicitly because C treats NaN as true. */
static uint32_t typed_condition(Emit *e, CExpr *expr);
static void branch_unless(Emit *e, CExpr *expr, CWords *exits);
static void patch_exits(Emit *e, CWords *exits, uint32_t target);

/* ---------- typed scalar lowering ---------- */

/* A C arithmetic value in a typed register. Integers narrower than a word
 * keep their canonical sign- or zero-extended value in an i32. */
static uint32_t typed_kind(CType *t) {
  switch (t->kind) {
  case C_LONG:
  case C_ULONG:
  case C_LLONG:
  case C_ULLONG:
    return ZX01_I64;
  case C_FLOAT:
    return ZX01_F32;
  case C_DOUBLE:
    return ZX01_F64;
  default:
    return ZX01_I32;
  }
}

static int typed_float(CType *t) {
  return t->kind == C_FLOAT || t->kind == C_DOUBLE;
}

static int typed_signed(CType *t) {
  return !t->is_unsigned && t->kind != C_BOOL;
}

static uint32_t typed_const(Emit *e, uint32_t type, uint64_t bits) {
  return TEMP(e, TYPED_CONST, type, (uint32_t)bits, (uint32_t)(bits >> 32));
}

static uint32_t typed_integer(Emit *e, CType *t, uint64_t bits) {
  /* Both word kinds use the same low 32 bits, including negative literals. */
  if (t->kind == C_INT || t->kind == C_UINT) {
    return TEMP(e, TYPED_CONST, ZX01_I32, (uint32_t)bits, 0);
  }
  size_t width = c99_width(t);
  if (t->kind == C_BOOL) {
    bits = bits != 0;
  } else if (width < 8) {
    uint64_t mask = (UINT64_C(1) << (width * 8)) - 1;
    bits &= mask;
    if (typed_signed(t) && ((bits >> (width * 8 - 1)) & 1)) {
      bits |= ~mask;
    }
    bits = (uint32_t)bits;
  }
  return typed_const(e, typed_kind(t), bits);
}

static uint32_t typed_number(Emit *e, CType *t, double value) {
  if (t->kind == C_FLOAT) {
    float f = (float)value;
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    return typed_const(e, ZX01_F32, bits);
  }
  if (t->kind == C_DOUBLE) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    return typed_const(e, ZX01_F64, bits);
  }
  return typed_integer(e, t, (uint64_t)(int64_t)value);
}

static uint32_t typed_zero(Emit *e, CType *t) {
  return typed_const(e, typed_kind(t), 0);
}

static uint32_t typed_op(Emit *e, uint32_t type, uint32_t op, uint32_t a, uint32_t b) {
  return TEMP(e, TYPED, type, op, a, b);
}

static uint32_t typed_compare(Emit *e, uint32_t type, uint32_t predicate, uint32_t a,
                              uint32_t b) {
  return TEMP(e, TYPED_COMPARE, type, predicate, a, b);
}

static uint32_t typed_convert(Emit *e, uint32_t mode, uint32_t from, uint32_t to,
                              uint32_t v) {
  return TEMP(e, TYPED_CONVERT, mode, from, to, v);
}

/* A comparison or truth value as the C int 0 or 1. */
static uint32_t typed_truth(Emit *e, uint32_t condition) {
  uint32_t one = typed_const(e, ZX01_I32, 1), zero = typed_const(e, ZX01_I32, 0);
  return TEMP(e, TYPED_SELECT, condition, one, zero);
}

static uint32_t typed_nonzero(Emit *e, uint32_t v, CType *t) {
  uint32_t type = typed_kind(t);
  return typed_compare(e, type, 1, v, typed_const(e, type, 0));
}

static uint32_t typed_narrow(Emit *e, uint32_t v, CType *to) {
  if (to->kind == C_BOOL) {
    return typed_truth(e,
                       typed_compare(e, ZX01_I32, 1, v, typed_const(e, ZX01_I32, 0)));
  }
  size_t width = c99_width(to);
  if (width >= 4) {
    return v;
  }
  uint32_t bits = (uint32_t)width * 8;
  if (to->is_unsigned) {
    return typed_op(e, ZX01_I32, ZX01_BAND, v,
                    typed_const(e, ZX01_I32, (UINT32_C(1) << bits) - 1));
  }
  uint32_t shift = typed_const(e, ZX01_I32, 32 - bits);
  return typed_op(e, ZX01_I32, ZX01_ASHR, typed_op(e, ZX01_I32, ZX01_SHL, v, shift),
                  shift);
}

/* C conversions between arithmetic types. Out-of-range floating conversions
 * trap where C leaves them undefined. */
static int linear_cast(Emit *e, uint32_t v, CType *from, CType *to, uint32_t *out);

static uint32_t typed_cast(Emit *e, uint32_t v, CType *from, CType *to) {
  if (from == to) {
    return v;
  }
  /* A word crosses the numeric call boundary in one conversion. Neither
     direction needs pointer handling, narrowing or a temporary box. */
  if (from->kind == C_DOUBLE && (to->kind == C_INT || to->kind == C_UINT)) {
    return typed_convert(e, to->is_unsigned ? 6 : 5, ZX01_F64, ZX01_I32, v);
  }
  if (to->kind == C_DOUBLE && (from->kind == C_INT || from->kind == C_UINT)) {
    return typed_convert(e, from->is_unsigned ? 4 : 3, ZX01_I32, ZX01_F64, v);
  }
  uint32_t linear;
  if (linear_cast(e, v, from, to, &linear)) {
    return linear;
  }
  if (to->kind == C_BOOL) {
    return from->kind == C_BOOL ? v : typed_truth(e, typed_nonzero(e, v, from));
  }
  uint32_t source = typed_kind(from), target = typed_kind(to);
  if (typed_float(from)) {
    if (typed_float(to)) {
      return source == target
                 ? v
                 : typed_convert(e, target == ZX01_F64 ? 7 : 8, source, target, v);
    }
    if (target == ZX01_I64) {
      return typed_convert(e, to->is_unsigned ? 6 : 5, source, ZX01_I64, v);
    }
    int word = to->is_unsigned && c99_width(to) == 4;
    return typed_narrow(e, typed_convert(e, word ? 6 : 5, source, ZX01_I32, v), to);
  }
  if (typed_float(to)) {
    return typed_convert(e, typed_signed(from) ? 3 : 4, source, target, v);
  }
  if (target == ZX01_I64) {
    return source == ZX01_I64
               ? v
               : typed_convert(e, typed_signed(from) ? 1 : 2, ZX01_I32, ZX01_I64, v);
  }
  if (source == ZX01_I64) {
    return typed_narrow(e, typed_convert(e, 0, ZX01_I64, ZX01_I32, v), to);
  }
  if (c99_width(to) < c99_width(from) || to->is_unsigned != from->is_unsigned) {
    return typed_narrow(e, v, to);
  }
  return v;
}

static int typed_comparison(int op) {
  return op == C_TOK_EQUAL || op == C_TOK_NOT_EQUAL || op == '<' || op == '>' ||
         op == C_TOK_LESS_EQUAL || op == C_TOK_GREATER_EQUAL;
}

/* Operands already share the usual arithmetic type. A comparison yields a
 * bool register; every other operator yields a value of that type. */
static uint32_t typed_binary(Emit *e, int op, uint32_t a, uint32_t b, CType *type) {
  uint32_t kind = typed_kind(type);
  int floating = typed_float(type), u = type->is_unsigned;
  uint32_t code;
  switch (op) {
  case '+':
    code = ZX01_ADD;
    break;
  case '-':
    code = ZX01_SUB;
    break;
  case '*':
    code = ZX01_MUL;
    break;
  case '/':
    code = floating ? ZX01_DIV : u ? ZX01_UDIV : ZX01_SDIV;
    break;
  case '%':
    code = floating ? ZX01_FREM : u ? ZX01_UREM : ZX01_SREM;
    break;
  case '&':
    code = ZX01_BAND;
    break;
  case '|':
    code = ZX01_BOR;
    break;
  case '^':
    code = ZX01_XOR;
    break;
  case C_TOK_SHIFT_LEFT:
    code = ZX01_SHL;
    break;
  case C_TOK_SHIFT_RIGHT:
    code = u ? ZX01_LSHR : ZX01_ASHR;
    break;
  default: {
    uint32_t base = floating ? 10 : u ? 6 : 2;
    uint32_t predicate = op == C_TOK_EQUAL           ? 0
                         : op == C_TOK_NOT_EQUAL     ? 1
                         : op == '<'                 ? base
                         : op == C_TOK_LESS_EQUAL    ? base + 1
                         : op == '>'                 ? base + 2
                         : op == C_TOK_GREATER_EQUAL ? base + 3
                                                     : UINT32_MAX;
    if (predicate == UINT32_MAX) {
      c99_error(e->m->c, 0, e->m->module->path, "binary operator %d is not typed", op);
    }
    return typed_compare(e, kind, predicate, a, b);
  }
  }
  return typed_op(e, kind, code, a, b);
}

static uint32_t typed_increment(Emit *e, uint32_t v, CType *type, int up) {
  uint32_t kind = typed_kind(type);
  uint32_t one =
      typed_float(type) ? typed_number(e, type, 1.0) : typed_const(e, kind, 1);
  uint32_t value = typed_op(e, kind, up ? ZX01_ADD : ZX01_SUB, v, one);
  return kind == ZX01_I32 ? typed_narrow(e, value, type) : value;
}

static uint32_t typed_value(Emit *e, CExpr *expr);
static uint32_t linear_name(Emit *e, CVar *var);
static int linear_special(Emit *e, CExpr *x, uint32_t *out);
static int linear_dynamic(CType *t);
static int linear_pointer_operands(CExpr *x);
static uint32_t linear_compare(Emit *e, CExpr *x);
static uint32_t linear_dynamic_truth(Emit *e, uint32_t v);

static uint32_t typed_condition(Emit *e, CExpr *expr) {
  if (c99_is_nonreal(expr->type)) {
    uint32_t truth =
        typed_cast(e, typed_value(e, expr), expr->type, c99_int_type(C_BOOL));
    return typed_compare(e, ZX01_I32, 1, truth, typed_const(e, ZX01_I32, 0));
  }
  if (linear_dynamic(expr->type)) {
    uint32_t truth = linear_dynamic_truth(e, typed_value(e, expr));
    return typed_compare(e, ZX01_I32, 1, truth, typed_const(e, ZX01_I32, 0));
  }
  if (expr->kind == CX_BINARY && typed_comparison(expr->op) &&
      (c99_is_nonreal(expr->a->type) || c99_is_nonreal(expr->b->type))) {
    return typed_nonzero(e, typed_value(e, expr), expr->type);
  }
  if (expr->kind == CX_BINARY && typed_comparison(expr->op) &&
      linear_pointer_operands(expr)) {
    return linear_compare(e, expr);
  }
  if (expr->kind == CX_BINARY && typed_comparison(expr->op)) {
    uint32_t a = typed_value(e, expr->a);
    uint32_t b = typed_value(e, expr->b);
    return typed_binary(e, expr->op, a, b, expr->a->type);
  }
  return typed_nonzero(e, typed_value(e, expr), expr->type);
}

static void patch_exits(Emit *e, CWords *exits, uint32_t target) {
  for (size_t i = 0; i < exits->count; i++) {
    uint32_t at = exits->data[i];
    patch(e, at, e->out->code[at].op == ZX_OP_BRANCH, target);
  }
  words_free(exits);
}

/* These value operations return 0 or 1, which a branch can test as it is. */
static int truth_intrinsic(const char *name) {
  return !strcmp(name, "__zxv_same") || !strcmp(name, "__zxv_is_closure") ||
         !strcmp(name, "__zxv_is_bytes");
}

/* Continues when EXPR is true. The branches taken when it is false are added
 * to EXITS, which patch_exits later sends to one place. */
static void branch_unless(Emit *e, CExpr *expr, CWords *exits) {
  if (expr->kind == CX_LOGICAL && expr->op == C_TOK_LOGICAL_AND) {
    branch_unless(e, expr->a, exits);
    branch_unless(e, expr->b, exits);
    return;
  }
  if (expr->kind == CX_LOGICAL) {
    CWords left = {0};
    branch_unless(e, expr->a, &left);
    uint32_t done = jump(e);
    patch_exits(e, &left, here(e));
    branch_unless(e, expr->b, exits);
    patch(e, done, 0, here(e));
    return;
  }
  if (expr->kind == CX_UNARY && expr->op == '!' && !c99_is_nonreal(expr->a->type)) {
    CExpr *a = expr->a;
    if (linear_dynamic(a->type) || a->kind == CX_LOGICAL ||
        (a->kind == CX_UNARY && a->op == '!') ||
        (a->kind == CX_BINARY && typed_comparison(a->op))) {
      CWords inner = {0};
      branch_unless(e, a, &inner);
      words_push(exits, jump(e));
      patch_exits(e, &inner, here(e));
      return;
    }
    uint32_t type = typed_kind(a->type);
    uint32_t v = typed_value(e, a);
    words_push(exits, EMIT(e, BRANCH,
                           typed_compare(e, type, 0, v, typed_const(e, type, 0)), 0));
    return;
  }
  if (expr->kind == CX_CALL && expr->a->kind == CX_NAME &&
      truth_intrinsic(((CVar *)expr->a->cast)->name)) {
    uint32_t truth = value_intrinsic(e, expr, ((CVar *)expr->a->cast)->name);
    words_push(exits, EMIT(e, BRANCH, truth, 0));
    return;
  }
  if (expr->kind == CX_CONDITIONAL) {
    if (expr->integer) {
      branch_unless(e, expr->integer == 1 ? expr->b : expr->c, exits);
      return;
    }
    CWords other = {0};
    branch_unless(e, expr->a, &other);
    branch_unless(e, expr->b, exits);
    uint32_t done = jump(e);
    patch_exits(e, &other, here(e));
    branch_unless(e, expr->c, exits);
    patch(e, done, 0, here(e));
    return;
  }
  uint32_t condition =
      linear_dynamic(expr->type) ? typed_value(e, expr) : typed_condition(e, expr);
  words_push(exits, EMIT(e, BRANCH, condition, 0));
}

/* The value of an int or unsigned int constant, also behind such casts. */
static int constant_word(CExpr *expr, double *value) {
  CType *t = expr->type;
  if (!c99_is_integer(t) || t->kind == C_BOOL || c99_width(t) != 4) {
    return 0;
  }
  uint32_t word;
  if (expr->kind == CX_INT) {
    word = (uint32_t)expr->integer;
  } else if (expr->kind == CX_CAST && constant_word(expr->a, value)) {
    word = (uint32_t)(int64_t)*value;
  } else {
    return 0;
  }
  *value = typed_signed(t) ? (double)(int32_t)word : (double)word;
  return 1;
}

static uint32_t typed_value(Emit *e, CExpr *expr) {
  uint32_t linear;
  switch (expr->kind) {
  case CX_INT:
    return typed_integer(e, expr->type, expr->integer);
  case CX_FLOAT:
    return typed_number(e, expr->type, expr->number);
  case CX_NAME: {
    CVar *var = (CVar *)expr->cast;
    return var->storage == 4 ? typed_integer(e, expr->type, (uint64_t)var->enum_value)
                             : linear_name(e, var);
  }
  case CX_POPCOUNT:
  case CX_CTZ: {
    /* Count bits in each byte using only the operand's unsigned word width.
     * For ctz, isolate the low set bit and count the ones below it. */
    uint32_t value = typed_value(e, expr->a), kind = typed_kind(expr->a->type);
    unsigned width = kind == ZX01_I64 ? 64 : 32;
    uint64_t ones = width == 64 ? UINT64_MAX : UINT32_MAX;
    if (expr->kind == CX_CTZ) {
      uint32_t neg = typed_op(e, kind, ZX01_NEG, value, value);
      value = typed_op(e, kind, ZX01_BAND, value, neg);
      value = typed_op(e, kind, ZX01_SUB, value, typed_const(e, kind, 1));
    }
    for (unsigned bits = 1; bits <= 4; bits *= 2) {
      uint32_t mask = typed_const(e, kind, ones / ((1u << bits) + 1));
      uint32_t lo = typed_op(e, kind, ZX01_BAND, value, mask);
      uint32_t hi = typed_op(e, kind, ZX01_LSHR, value, typed_const(e, kind, bits));
      hi = typed_op(e, kind, ZX01_BAND, hi, mask);
      value = typed_op(e, kind, ZX01_ADD, lo, hi);
    }
    /* The high byte of the product sums all byte counts without carry. */
    value = typed_op(e, kind, ZX01_MUL, value, typed_const(e, kind, ones / 255));
    value = typed_op(e, kind, ZX01_LSHR, value, typed_const(e, kind, width - 8));
    return typed_cast(e, value, expr->a->type, expr->type);
  }
  case CX_BSWAP: {
    /* Exchange adjacent bytes, then adjacent pairs and finally words.
     * Evaluate the operand once, even if it reads volatile storage. */
    uint32_t value = typed_value(e, expr->a), kind = typed_kind(expr->type);
    unsigned width = (unsigned)c99_sizeof(e->m->c, expr->type) * 8;
    for (unsigned bits = 8; bits < width; bits *= 2) {
      uint64_t pattern = UINT64_MAX / ((UINT64_C(1) << bits) + 1);
      if (width < 64) {
        pattern &= (UINT64_C(1) << width) - 1;
      }
      uint32_t mask = typed_const(e, kind, pattern);
      uint32_t shift = typed_const(e, kind, bits);
      uint32_t a = typed_op(e, kind, ZX01_BAND, value, mask);
      uint32_t b = typed_op(e, kind, ZX01_LSHR, value, shift);
      a = typed_op(e, kind, ZX01_SHL, a, shift);
      b = typed_op(e, kind, ZX01_BAND, b, mask);
      value = typed_op(e, kind, ZX01_BOR, a, b);
    }
    return value;
  }
  case CX_UNARY: {
    if (linear_special(e, expr, &linear)) {
      return linear;
    }
    if (expr->op == '!') {
      uint32_t zero = typed_zero(e, expr->a->type);
      uint32_t value = typed_value(e, expr->a);
      return typed_truth(e,
                         typed_compare(e, typed_kind(expr->a->type), 0, value, zero));
    }
    uint32_t v = typed_cast(e, typed_value(e, expr->a), expr->a->type, expr->type);
    uint32_t kind = typed_kind(expr->type);
    if (expr->op == '-') {
      return typed_op(e, kind, ZX01_NEG, v, v);
    }
    if (expr->op == '~') {
      uint32_t ones = typed_const(e, kind, kind == ZX01_I64 ? UINT64_MAX : UINT32_MAX);
      return typed_narrow(e, typed_op(e, kind, ZX01_XOR, v, ones), expr->type);
    }
    return v;
  }
  case CX_BINARY: {
    /* Real arithmetic needs no pointer or complex handling. A bitwise OR
     * can still assemble a checked little-endian load from individual bytes. */
    if ((expr->op == '|' || expr->a->type->kind > C_DOUBLE ||
         expr->b->type->kind > C_DOUBLE) &&
        linear_special(e, expr, &linear)) {
      return linear;
    }
    uint32_t a = typed_value(e, expr->a);
    uint32_t b = typed_value(e, expr->b);
    if (typed_comparison(expr->op)) {
      return typed_truth(e, typed_binary(e, expr->op, a, b, expr->a->type));
    }
    if (expr->op == C_TOK_SHIFT_LEFT || expr->op == C_TOK_SHIFT_RIGHT) {
      b = typed_cast(e, b, expr->b->type, expr->a->type);
    }
    return typed_binary(e, expr->op, a, b, expr->type);
  }
  case CX_LOGICAL: {
    uint32_t result = fresh(e);
    CWords exits = {0};
    move(e, result, typed_const(e, ZX01_I32, 0));
    branch_unless(e, expr, &exits);
    move(e, result, typed_const(e, ZX01_I32, 1));
    patch_exits(e, &exits, here(e));
    return result;
  }
  case CX_CONDITIONAL: {
    if (expr->integer) {
      return typed_value(e, expr->integer == 1 ? expr->b : expr->c);
    }
    CWords exits = {0};
    branch_unless(e, expr->a, &exits);
    uint32_t result = fresh(e);
    if (expr->type->kind == C_VOID) {
      typed_value(e, expr->b);
      uint32_t done = jump(e);
      patch_exits(e, &exits, here(e));
      typed_value(e, expr->c);
      patch(e, done, 0, here(e));
      return result;
    }
    move(e, result, typed_value(e, expr->b));
    uint32_t done = jump(e);
    patch_exits(e, &exits, here(e));
    move(e, result, typed_value(e, expr->c));
    patch(e, done, 0, here(e));
    return result;
  }
  case CX_CAST:
    if (expr->cast->kind == C_VOID) {
      typed_value(e, expr->a);
      return undefined_value(e);
    }
    double constant;
    if (expr->cast->kind == C_DOUBLE && constant_word(expr->a, &constant)) {
      return typed_number(e, expr->cast, constant);
    }
    return typed_cast(e, typed_value(e, expr->a), expr->a->type, expr->cast);
  case CX_COMMA:
    typed_value(e, expr->a);
    return typed_value(e, expr->b);
  default:
    if (linear_special(e, expr, &linear)) {
      return linear;
    }
    c99_error(e->m->c, expr->line, expr->file, "internal: untyped expression kind %d",
              expr->kind);
  }
}

/* ---------- linear C memory ---------- */

/* In linear mode every C function has a typed body over the runtime's linear
   memory. A pointer is an i32 byte offset and an aggregate value is the
   address of its first byte. Only zx_value and function values stay
   dynamic; a null function pointer is the Number 0. */

static uint32_t linear_value(Emit *e, CExpr *x);
static uint32_t linear_address(Emit *e, CExpr *x);
static void linear_init(Emit *e, uint32_t base, CType *type, CExpr *init);
static int program_entry(Emit *e);
static void normal_termination(Emit *e);
static void clear_above(Emit *e, uint32_t watermark);
static void emit_unwind(Emit *e);

static _Noreturn void linear_unsupported(Emit *e, CExpr *x, const char *what) {
  c99_error(e->m->c, x ? x->line : e->line, x ? x->file : e->m->module->path,
            "%s is not supported in linear C memory yet", what);
}

static int linear_dynamic(CType *t) {
  return t->kind == C_VALUE || function_pointer(t);
}

static int linear_aggregate(CType *t) {
  return t->kind == C_RECORD || t->kind == C_ARRAY;
}

static int linear_address_type(CType *t) {
  return (t->kind == C_POINTER && !function_pointer(t)) || linear_aggregate(t);
}

static CType *linear_word(void) {
  return c99_int_type(C_UINT);
}

/* A complex value is an immutable {real, imag} object, as in scalar code. */
static uint32_t linear_kind(Emit *e, CType *t) {
  (void)e;
  if (t->kind >= C_BOOL && t->kind <= C_DOUBLE) {
    return typed_kind(t);
  }
  if (linear_dynamic(t) || c99_is_nonreal(t)) {
    return ZX01_DYN;
  }
  return linear_address_type(t) ? ZX01_I32 : typed_kind(t);
}

static uint32_t linear_word_const(Emit *e, uint32_t value) {
  return typed_const(e, ZX01_I32, value);
}

/* A slot of TYPE holds an i32 as an i64. Compiled code reads that as it is, while other
 * numbers in slots are float64. */
static uint32_t linear_slot_kind(uint32_t type) {
  return type == ZX01_I32 ? ZX01_I64 : type;
}

static uint32_t linear_slot_get(Emit *e, uint32_t slot, uint32_t type) {
  uint32_t v = TEMP(e, GLOBAL_GET, (uint32_t)e->m->module->index, slot);
  return type == ZX01_I32 ? typed_convert(e, 0, ZX01_I64, ZX01_I32, v) : v;
}

static void linear_slot_set(Emit *e, uint32_t slot, uint32_t type, uint32_t v) {
  if (type == ZX01_I32) {
    v = typed_convert(e, 2, ZX01_I32, ZX01_I64, v);
  }
  EMIT(e, GLOBAL_SET, (uint32_t)e->m->module->index, slot, v);
}

static uint32_t linear_offset(Emit *e, uint32_t address, size_t offset) {
  return offset ? typed_op(e, ZX01_I32, ZX01_ADD, address,
                           linear_word_const(e, (uint32_t)offset))
                : address;
}

static uint32_t linear_unit_base(Emit *e, C99 *unit);

/* Keep pointer values distinct until dereference. A bulk write of zero bytes
   must not trigger the read-only check, even when its count is register 0. */
static uint32_t linear_access(Emit *e, uint32_t address, int writing,
                              const uint32_t *count, size_t width) {
  C99 *unit = e->m->view_unit, *pages = e->m->page_unit;
  if ((!unit && !pages) || !e->fn || e->fn == e->m->c->initializer ||
      e->fn == e->m->c->page_span || (pages && e->fn == pages->page_address) ||
      (unit && e->fn == unit->view_address)) {
    return address;
  }
  if (pages) {
    if (pages != e->m->c) {
      linear_unit_base(e, pages);
    }
    uint32_t size = count ? *count : linear_word_const(e, (uint32_t)width);
    uint32_t mode = linear_word_const(e, writing);
    address = TEMP(e, DIRECT, pages->page_address->typed_index, address, size, mode);
  }
  if (!unit) {
    return address;
  }
  if (unit != e->m->c) {
    linear_unit_base(e, unit);
  }
  uint32_t access = writing && count ? *count : linear_word_const(e, writing);
  return TEMP(e, DIRECT, unit->view_address->typed_index, address, access);
}

static uint32_t linear_view(Emit *e, uint32_t address, int writing,
                            const uint32_t *count) {
  return linear_access(e, address, writing, count, 1);
}

static uint32_t linear_memory(Emit *e, unsigned op, uint32_t a, uint32_t b,
                              uint32_t c) {
  switch (op) {
  case ZX_MEMORY_COMPARE:
    a = linear_view(e, a, 0, &c);
    b = linear_view(e, b, 0, &c);
    break;
  case ZX_MEMORY_COPY:
    b = linear_view(e, b, 0, &c);
    a = linear_view(e, a, 1, &c);
    break;
  case ZX_MEMORY_FILL:
  case ZX_MEMORY_TREE_DATA:
  case ZX_MEMORY_UNIT_DATA:
    a = linear_view(e, a, 1, &c);
    break;
  case ZX_MEMORY_SHA256:
    b = linear_access(e, b, 0, &c, 64);
    a = linear_access(e, a, 1, NULL, 32);
    break;
  case ZX_MEMORY_DATA:
    a = linear_view(e, a, 1, NULL);
    break;
  case ZX_MEMORY_LENGTH:
  case ZX_MEMORY_TEXT:
  case ZX_MEMORY_TEXT_BYTES:
  case ZX_MEMORY_BYTES:
  case ZX_MEMORY_UNITS:
  case ZX_MEMORY_TREE:
  case ZX_MEMORY_ARRAY:
    a = linear_view(e, a, 0, NULL);
    break;
  }
  return TEMP(e, TYPED_MEMORY, op, a, b, c);
}

static uint32_t linear_zero(Emit *e, CType *t) {
  if (linear_dynamic(t)) {
    return number(e, 0.0);
  }
  if (c99_is_nonreal(t)) {
    return complex_value(e, t, number(e, 0.0), number(e, 0.0));
  }
  return typed_zero(e, linear_address_type(t) ? linear_word() : t);
}

static void frame_object(Emit *e, CType *type, size_t offset, uint32_t parameter) {
  size_t bytes = c99_sizeof(e->m->c, type), count = e->objects.count / 3;
  if (offset <= UINT32_MAX / 2 && bytes <= UINT32_MAX / 2) {
    words_push(&e->objects, (uint32_t)offset);
    words_push(&e->objects, (uint32_t)bytes);
    words_push(&e->objects, parameter);
    e->object_types = resize_array(e->object_types, count + 1, sizeof *e->object_types);
    e->object_types[count] = type;
  }
}

/* Automatic objects in memory live in the function's shadow stack frame. */
static size_t linear_frame_offset(Emit *e, CType *type) {
  if (!e->frame_reg) {
    linear_unsupported(e, NULL, "an object with automatic storage here");
  }
  size_t bytes = c99_sizeof(e->m->c, type), align = c99_align(type);
  if (align > 16) {
    align = 16;
  }
  size_t offset = (e->frame_bytes + align - 1) / align * align;
  e->frame_bytes = offset + (bytes ? bytes : 1);
  frame_object(e, type, offset, 0);
  return offset;
}

static uint32_t linear_frame(Emit *e, CType *type) {
  return linear_offset(e, e->frame_reg, linear_frame_offset(e, type));
}

/* A record that is the result of a call or a literal is new storage that nothing else
   refers to. */
static int new_record(const CExpr *x) {
  return x->type->kind == C_RECORD && (x->kind == CX_CALL || x->kind == CX_COMPOUND);
}

/* The storage for a new record: the place that linear_record chose, or the frame. */
static uint32_t record_place(Emit *e, CType *type) {
  uint32_t place = e->record_at;
  e->record_at = 0;
  return place ? place : linear_frame(e, type);
}

/* Another unit's static area exists once its initializer has run. */
static uint32_t linear_unit_base(Emit *e, C99 *unit) {
  if (!unit || unit == e->m->c) {
    e->static_used = 1;
    return e->static_reg;
  }
  return TEMP(e, DIRECT, unit->function_base + unit->function_count + 1);
}

static void static_user(CStatic *s, uint32_t index) {
  for (size_t i = 0; i < s->users.count; i++) {
    if (s->users.data[i] == index) {
      return;
    }
  }
  words_push(&s->users, index);
}

static uint32_t linear_static(Emit *e, CVar *var) {
  CVar *def = var->definition ? var->definition : var;
  if (def->slot < 0) {
    c99_error(e->m->c, var->line, var->file,
              "undefined reference to data symbol '%s' in portable ZX image",
              var->name);
  }
  if (def->storage == 1 && def->type->kind == C_ARRAY && def->static_entry) {
    static_user(def->static_entry, e->index);
  }
  return linear_offset(e, linear_unit_base(e, def->unit), (size_t)def->slot);
}

static uint32_t linear_load_kind(Emit *e, CType *t) {
  if (linear_dynamic(t)) {
    return ZX_LOAD_VALUE;
  }
  if (c99_is_nonreal(t)) {
    linear_unsupported(e, NULL, "a complex value");
  }
  if (t->kind == C_POINTER) {
    return ZX_LOAD_POINTER;
  }
  if (t->kind == C_FLOAT || t->kind == C_DOUBLE) {
    return t->kind == C_FLOAT ? ZX_LOAD_F32 : ZX_LOAD_F64;
  }
  size_t width = c99_width(t);
  int u = t->is_unsigned || t->kind == C_BOOL;
  return width == 1   ? (u ? ZX_LOAD_U8 : ZX_LOAD_S8)
         : width == 2 ? (u ? ZX_LOAD_U16 : ZX_LOAD_S16)
         : width == 8 ? ZX_LOAD_I64
                      : ZX_LOAD_I32;
}

static int static_data(CExpr *x);

static uint32_t linear_store_kind(Emit *e, CType *t) {
  if (linear_dynamic(t)) {
    return ZX_STORE_VALUE;
  }
  if (c99_is_nonreal(t)) {
    linear_unsupported(e, NULL, "a complex value");
  }
  if (t->kind == C_POINTER) {
    return ZX_STORE_POINTER;
  }
  if (t->kind == C_FLOAT || t->kind == C_DOUBLE) {
    return t->kind == C_FLOAT ? ZX_STORE_F32 : ZX_STORE_F64;
  }
  size_t width = c99_width(t);
  return width == 1   ? ZX_STORE_I8
         : width == 2 ? ZX_STORE_I16
         : width == 8 ? ZX_STORE_I64
                      : ZX_STORE_I32;
}

/* C leaves the order of a call's arguments open, and C compilers differ. Code that
 * lowers two operands names each first, so every build of this compiler writes the same
 * image. */

/* The real and imaginary parts as f64 from a complex value. */
static uint32_t linear_part(Emit *e, uint32_t v, const char *key) {
  return TEMP(e, TYPED_UNBOX, ZX01_F64, component(e, v, key));
}

static uint32_t linear_load(Emit *e, uint32_t address, CType *t) {
  if (linear_aggregate(t)) {
    return address;
  }
  address = linear_access(e, address, 0, NULL, c99_width(t));
  if (c99_is_nonreal(t)) {
    CType *part = c99_component_type(t);
    CType *real = c99_int_type(C_DOUBLE);
    size_t width = c99_width(part);
    uint32_t x = TEMP(e, TYPED_LOAD, linear_load_kind(e, part), address);
    if (c99_is_imaginary(t)) {
      uint32_t zero = number(e, 0.0);
      return complex_value(e, t, zero, typed_cast(e, x, part, real));
    }
    uint32_t y = TEMP(e, TYPED_LOAD, linear_load_kind(e, part),
                      linear_offset(e, address, width));
    y = typed_cast(e, y, part, real);
    x = typed_cast(e, x, part, real);
    return complex_value(e, t, x, y);
  }
  if (t->kind == C_FUNCTION || t->kind == C_VOID) {
    linear_unsupported(e, NULL, "loading a function or void object");
  }
  return TEMP(e, TYPED_LOAD, linear_load_kind(e, t), address);
}

#include "record_fields.h"

/* Copies a record or an array. Dynamic values carry their side-table entries to the
 * destination. Compiled code has to look for them, so a small record that cannot hold
 * any moves as its fields. */
static void linear_copy(Emit *e, uint32_t to, uint32_t from, CType *type) {
  CObject fields = {0};
  if (type->kind == C_RECORD && !e->m->view_unit && !e->m->page_unit &&
      !holds_bytes(type) && object_fields(e, &fields, type, 0)) {
    uint32_t words[FIELD_LIMIT];
    field_values(e, from, &fields, words);
    for (uint32_t i = 0; i < fields.count; i++) {
      EMIT(e, TYPED_STORE, field_store(fields.fields[i].load),
           linear_offset(e, to, fields.fields[i].offset), words[i]);
    }
    return;
  }
  uint32_t size = linear_word_const(e, (uint32_t)c99_sizeof(e->m->c, type));
  linear_memory(e, ZX_MEMORY_COPY, to, from, size);
}

/* Write a record to storage that X cannot read. */
static void linear_record(Emit *e, uint32_t to, CExpr *x, CType *type) {
  e->record_at = new_record(x) ? to : 0;
  int placed = e->record_at != 0;
  uint32_t v = linear_value(e, x);
  /* A builtin function has its own storage for a record. */
  if (!placed || e->record_at) {
    linear_copy(e, to, v, type);
  }
  e->record_at = 0;
}

static void linear_store(Emit *e, uint32_t address, uint32_t v, CType *t) {
  if (t->kind != C_RECORD) {
    address = linear_access(e, address, 1, NULL, c99_width(t));
  }
  if (c99_is_nonreal(t)) {
    CType *part = c99_component_type(t);
    CType *real = c99_int_type(C_DOUBLE);
    uint32_t x = typed_cast(e, linear_part(e, v, "real"), real, part);
    uint32_t y = typed_cast(e, linear_part(e, v, "imag"), real, part);
    if (c99_is_imaginary(t)) {
      EMIT(e, TYPED_STORE, linear_store_kind(e, part), address, y);
      return;
    }
    EMIT(e, TYPED_STORE, linear_store_kind(e, part), address, x);
    EMIT(e, TYPED_STORE, linear_store_kind(e, part),
         linear_offset(e, address, c99_width(part)), y);
    return;
  }
  if (t->kind == C_RECORD) {
    linear_copy(e, address, v, t);
    return;
  }
  if (t->kind == C_ARRAY) {
    c99_error(e->m->c, 0, e->m->module->path, "arrays are not assignable");
  }
  EMIT(e, TYPED_STORE, linear_store_kind(e, t), address, v);
}

/* An int 0 or 1 from the truth of a dynamic value. */
static uint32_t linear_dynamic_truth(Emit *e, uint32_t v) {
  uint32_t result = fresh(e);
  move(e, result, linear_word_const(e, 0));
  uint32_t at = EMIT(e, BRANCH, v, 0);
  move(e, result, linear_word_const(e, 1));
  patch(e, at, 1, here(e));
  return result;
}

/* Conversions involving addresses and dynamic values. Arithmetic
   conversions return 0 and use the scalar rules. */
static int linear_cast(Emit *e, uint32_t v, CType *from, CType *to, uint32_t *out) {
  if (to->kind == C_VOID) {
    *out = v;
    return 1;
  }
  if (c99_is_nonreal(from) || c99_is_nonreal(to)) {
    CType *real = c99_int_type(C_DOUBLE);
    if (!c99_is_nonreal(from)) {
      uint32_t x = typed_cast(e, v, from, real);
      *out = complex_value(e, to, x, number(e, 0.0));
    } else if (!c99_is_nonreal(to)) {
      uint32_t x = linear_part(e, v, "real");
      if (to->kind == C_BOOL) {
        uint32_t y = linear_part(e, v, "imag");
        uint32_t zero = typed_const(e, ZX01_F64, 0);
        y = typed_truth(e, typed_compare(e, ZX01_F64, 1, y, zero));
        x = typed_truth(e, typed_compare(e, ZX01_F64, 1, x, zero));
        *out = typed_op(e, ZX01_I32, ZX01_BOR, x, y);
      } else {
        *out = typed_cast(e, x, real, to);
      }
    } else if (from->kind == to->kind) {
      *out = v;
    } else {
      uint32_t y = linear_part(e, v, "imag");
      uint32_t x = linear_part(e, v, "real");
      *out = complex_value(e, to, x, y);
    }
    return 1;
  }
  int fd = linear_dynamic(from), td = linear_dynamic(to);
  if (fd || td) {
    if (fd && td) {
      *out = v;
    } else if (td) {
      *out = number(e, 0.0);
    } else if (to->kind == C_BOOL) {
      *out = linear_dynamic_truth(e, v);
    } else {
      linear_unsupported(e, NULL, "converting a function or zx_value to an object");
    }
    return 1;
  }
  int fa = linear_address_type(from), ta = linear_address_type(to);
  if (!fa && !ta) {
    return 0;
  }
  if (fa && ta) {
    *out = v;
  } else if (fa) {
    *out = typed_cast(e, v, linear_word(), to);
  } else {
    *out = typed_cast(e, v, from, linear_word());
  }
  return 1;
}

/* A C value as a dynamic operand: numbers and addresses become f64. */
static uint32_t linear_box(Emit *e, uint32_t v, CType *t) {
  if (t->kind == C_VOID || linear_dynamic(t) || c99_is_nonreal(t)) {
    return v;
  }
  CType *source = linear_address_type(t) ? linear_word() : t;
  return typed_cast(e, v, source, c99_int_type(C_DOUBLE));
}

static uint32_t linear_unbox(Emit *e, uint32_t v, CType *t) {
  if (t->kind == C_VOID || linear_dynamic(t) || c99_is_nonreal(t)) {
    return v;
  }
  uint32_t real = TEMP(e, TYPED_UNBOX, ZX01_F64, v);
  CType *target = linear_address_type(t) ? linear_word() : t;
  return typed_cast(e, real, c99_int_type(C_DOUBLE), target);
}

/* Dynamic calls pass 64-bit integers as {lo, hi} words, as declared. */
static uint32_t linear_abi_box(Emit *e, uint32_t v, CType *t) {
  if (!c99_is_wide_integer(t)) {
    return linear_box(e, v, t);
  }
  CType *real = c99_int_type(C_DOUBLE);
  uint32_t shift = typed_const(e, ZX01_I64, 32);
  uint32_t lo = typed_convert(e, 0, ZX01_I64, ZX01_I32, v);
  uint32_t hi = typed_convert(e, 0, ZX01_I64, ZX01_I32,
                              typed_op(e, ZX01_I64, ZX01_LSHR, v, shift));
  uint32_t parts[] = {name_index(e, "lo"), typed_cast(e, lo, linear_word(), real),
                      name_index(e, "hi"), typed_cast(e, hi, linear_word(), real)};
  return temporary(e, ZX_OP_OBJECT, parts, 4);
}

static uint32_t linear_abi_unbox(Emit *e, uint32_t v, CType *t) {
  if (!c99_is_wide_integer(t)) {
    return linear_unbox(e, v, t);
  }
  CType *real = c99_int_type(C_DOUBLE), *word = c99_int_type(C_ULLONG);
  uint32_t lo =
      typed_cast(e, TEMP(e, TYPED_UNBOX, ZX01_F64, component(e, v, "lo")), real, word);
  uint32_t hi =
      typed_cast(e, TEMP(e, TYPED_UNBOX, ZX01_F64, component(e, v, "hi")), real, word);
  uint32_t shift = typed_const(e, ZX01_I64, 32);
  return typed_op(e, ZX01_I64, ZX01_BOR, lo,
                  typed_op(e, ZX01_I64, ZX01_SHL, hi, shift));
}

static uint32_t linear_text(Emit *e, CExpr *arg) {
  size_t length;
  const char *text = constant_ascii(arg, &length);
  if (text) {
    return TEMP(e, STRING, frontend_string(e->frontend, text, length));
  }
  uint32_t address = linear_value(e, arg);
  return linear_memory(e, ZX_MEMORY_TEXT, address, address, address);
}

/* A <zx.h> argument converted by its C type. */
static uint32_t linear_argument_value(Emit *e, CExpr *item) {
  CType *type = item->type;
  if (type->kind == C_VALUE) {
    return linear_value(e, item);
  }
  if (c99_is_arithmetic(type) && !c99_is_nonreal(type)) {
    return linear_box(e, linear_value(e, item), type);
  }
  if (function_pointer(type)) {
    return callback_value(e, item);
  }
  if (type->kind == C_POINTER && type->base->kind == C_CHAR) {
    return linear_text(e, item);
  }
  c99_error(e->m->c, item->line, item->file,
            "expected a ZX value, number, UTF-8 string or callback function");
}

static uint32_t linear_function(Emit *e, CVar *var) {
  CFn *fn = var->function;
  SourceModule *owner = e->m->module;
  if (!fn && var->storage != 1) {
    fn = linked_function(e->m->c, var->name, var->type, &owner);
  }
  if (!fn) {
    c99_error(e->m->c, 0, e->m->module->path,
              "undefined reference to '%s' in portable ZX image", var->name);
  }
  if (owner != e->m->module) {
    linear_unit_base(e, owner->c99);
  }
  return TEMP(e, GLOBAL_GET, (uint32_t)owner->index, (uint32_t)fn->slot);
}

/* A static scalar whose address is never taken lives in a typed module
   slot instead of memory, so native code can keep it in a register. */
static int linear_promotable(CVar *var) {
  CType *t = var->type;
  return var->storage == 1 && !var->address_taken &&
         !(t->qualifiers & C_QUAL_VOLATILE) &&
         (!var->definition || var->definition == var) &&
         (c99_is_arithmetic(t) || t->kind == C_POINTER || t->kind == C_ENUM ||
          t->kind == C_VALUE) &&
         !c99_is_nonreal(t);
}

static uint32_t linear_slot(CVar *var) {
  CVar *def = var->definition ? var->definition : var;
  return def->storage == 1 ? def->pointer_slot : 0;
}

static uint32_t linear_variable(Emit *e, CVar *var) {
  if (var->storage == 0) {
    if (var->slot >= 0) {
      return linear_offset(e, e->frame_reg, (size_t)var->slot);
    }
    return var->reg;
  }
  if (var->storage == 1 || var->storage == 2) {
    return linear_static(e, var);
  }
  c99_error(e->m->c, var->line, var->file, "'%s' has no storage", var->name);
}

/* Bit-fields share a little-endian storage unit. */
static uint32_t linear_bits(Emit *e, uint32_t bits, CMember *member) {
  unsigned width = member->bit_width;
  if (width < 32) {
    bits = typed_op(e, ZX01_I32, ZX01_BAND, bits,
                    linear_word_const(e, UINT32_MAX >> (32 - width)));
    if (typed_signed(member->type)) {
      uint32_t shift = linear_word_const(e, 32 - width);
      bits = typed_op(e, ZX01_I32, ZX01_ASHR,
                      typed_op(e, ZX01_I32, ZX01_SHL, bits, shift), shift);
    }
  }
  CType *source = typed_signed(member->type) ? c99_int_type(C_INT) : linear_word();
  return typed_cast(e, bits, source, member->type);
}

static uint32_t linear_bit_load(Emit *e, uint32_t address, CMember *member) {
  uint32_t raw = linear_load(e, address, bit_storage(member));
  uint32_t shift = linear_word_const(e, member->bit_offset);
  return linear_bits(e, typed_op(e, ZX01_I32, ZX01_LSHR, raw, shift), member);
}

static uint32_t linear_bit_store(Emit *e, uint32_t address, uint32_t value,
                                 CMember *member) {
  CType *storage = bit_storage(member);
  uint32_t bits = typed_cast(e, value, member->type, linear_word());
  uint32_t mask = (UINT32_MAX >> (32 - member->bit_width)) << member->bit_offset;
  uint32_t others = linear_word_const(e, ~mask);
  uint32_t old =
      typed_op(e, ZX01_I32, ZX01_BAND, linear_load(e, address, storage), others);
  uint32_t shifted =
      typed_op(e, ZX01_I32, ZX01_SHL, bits, linear_word_const(e, member->bit_offset));
  shifted = typed_op(e, ZX01_I32, ZX01_BAND, shifted, linear_word_const(e, mask));
  linear_store(e, address, typed_op(e, ZX01_I32, ZX01_BOR, old, shifted), storage);
  return linear_bits(e, bits, member);
}

static uint32_t linear_scale(Emit *e, uint32_t index, CType *from, size_t stride) {
  index = typed_cast(e, index, from, linear_word());
  return stride == 1 ? index
                     : typed_op(e, ZX01_I32, ZX01_MUL, index,
                                linear_word_const(e, (uint32_t)stride));
}

static size_t linear_stride(Emit *e, CType *pointer) {
  size_t stride = c99_sizeof(e->m->c, pointer->base);
  return stride ? stride : 1;
}

/* Array decay changes an expression's type. The object itself has the
   declared member type or the element type of the indexed operand. */
static CExpr *linear_indexed(CExpr *x, CExpr **index) {
  int swap = !linear_address_type(x->a->type);
  *index = swap ? x->a : x->b;
  return swap ? x->b : x->a;
}

static CType *linear_object(CExpr *x) {
  CExpr *index;
  switch (x->kind) {
  case CX_MEMBER:
    return ((CMember *)x->b)->type;
  case CX_INDEX:
    return linear_indexed(x, &index)->type->base;
  case CX_UNARY:
    return x->op == '*' &&
                   (x->a->type->kind == C_POINTER || x->a->type->kind == C_ARRAY)
               ? x->a->type->base
               : x->type;
  default:
    return x->type;
  }
}

static uint32_t linear_address(Emit *e, CExpr *x) {
  switch (x->kind) {
  case CX_NAME: {
    CVar *var = (CVar *)x->cast;
    if (var->type->kind == C_FUNCTION) {
      break;
    }
    if (var->storage == 0 && !variable_memory(var)) {
      break;
    }
    return linear_variable(e, var);
  }
  case CX_STRING:
    return linear_value(e, x);
  case CX_UNARY:
    if (x->op != '*') {
      break;
    }
    return linear_value(e, x->a);
  case CX_INDEX: {
    CExpr *index, *pointer = linear_indexed(x, &index);
    uint32_t base = linear_value(e, pointer);
    uint32_t delta = linear_value(e, index);
    return typed_op(
        e, ZX01_I32, ZX01_ADD, base,
        linear_scale(e, delta, index->type, linear_stride(e, pointer->type)));
  }
  case CX_MEMBER: {
    CMember *member = (CMember *)x->b;
    return linear_offset(e, linear_value(e, x->a), member->offset);
  }
  case CX_COMPOUND: {
    uint32_t address = record_place(e, x->cast);
    uint32_t zero = linear_word_const(e, 0);
    uint32_t size = linear_word_const(e, (uint32_t)c99_sizeof(e->m->c, x->cast));
    linear_memory(e, ZX_MEMORY_FILL, address, zero, size);
    linear_init(e, address, x->cast, x->b);
    return address;
  }
  default:
    if (linear_aggregate(x->type)) {
      return linear_value(e, x);
    }
    break;
  }
  c99_error(e->m->c, x->line, x->file, "expression has no address in linear C memory");
}

/* Pointer and function comparisons as a bool register. */
static uint32_t linear_compare(Emit *e, CExpr *x) {
  if (linear_dynamic(x->a->type) || linear_dynamic(x->b->type)) {
    if (x->op != C_TOK_EQUAL && x->op != C_TOK_NOT_EQUAL) {
      linear_unsupported(e, x, "ordering function pointers");
    }
    uint32_t a = linear_value(e, x->a), b = linear_value(e, x->b);
    a = linear_dynamic(x->a->type) ? a : number(e, 0.0);
    b = linear_dynamic(x->b->type) ? b : number(e, 0.0);
    uint32_t equal = TEMP(e, ARITH, BIN_EQ, a, b);
    uint32_t truth = linear_dynamic_truth(e, equal);
    return typed_compare(e, ZX01_I32, x->op == C_TOK_EQUAL ? 1 : 0, truth,
                         linear_word_const(e, 0));
  }
  uint32_t a = typed_cast(e, linear_value(e, x->a), x->a->type, linear_word());
  uint32_t b = typed_cast(e, linear_value(e, x->b), x->b->type, linear_word());
  return typed_binary(e, x->op, a, b, linear_word());
}

static int linear_pointer_operands(CExpr *x) {
  return linear_address_type(x->a->type) || linear_address_type(x->b->type) ||
         linear_dynamic(x->a->type) || linear_dynamic(x->b->type);
}

static uint32_t linear_binary(Emit *e, CExpr *x) {
  if (typed_comparison(x->op)) {
    return typed_truth(e, linear_compare(e, x));
  }
  int pa = linear_address_type(x->a->type), pb = linear_address_type(x->b->type);
  if (x->op == '-' && pa && pb) {
    uint32_t a = linear_value(e, x->a), b = linear_value(e, x->b);
    uint32_t difference = typed_op(e, ZX01_I32, ZX01_SUB, a, b);
    size_t stride = linear_stride(e, x->a->type);
    if (stride != 1) {
      difference = typed_op(e, ZX01_I32, ZX01_SDIV, difference,
                            linear_word_const(e, (uint32_t)stride));
    }
    return typed_cast(e, difference, c99_int_type(C_INT), x->type);
  }
  if ((x->op == '+' || x->op == '-') && (pa || pb)) {
    CExpr *pointer = pa ? x->a : x->b, *index = pa ? x->b : x->a;
    uint32_t base = linear_value(e, pointer), count = linear_value(e, index);
    uint32_t delta = linear_scale(e, count, index->type, linear_stride(e, x->type));
    return typed_op(e, ZX01_I32, x->op == '-' ? ZX01_SUB : ZX01_ADD, base, delta);
  }
  linear_unsupported(e, x, "this pointer operation");
}

/* The value after a compound assignment, from the old value. */
static uint32_t linear_combine(Emit *e, CExpr *x, uint32_t old, CType *type) {
  if (x->op == '=') {
    return typed_cast(e, linear_value(e, x->b), x->b->type, type);
  }
  if (linear_address_type(type)) {
    uint32_t count = linear_value(e, x->b);
    uint32_t delta = linear_scale(e, count, x->b->type, linear_stride(e, type));
    return typed_op(e, ZX01_I32, x->op == '-' ? ZX01_SUB : ZX01_ADD, old, delta);
  }
  if (c99_is_nonreal(type) || c99_is_nonreal(x->b->type)) {
    CType *operation = c99_is_nonreal(x->b->type) ? x->b->type : type;
    uint32_t left = typed_cast(e, old, type, operation);
    uint32_t right = typed_cast(e, linear_value(e, x->b), x->b->type, operation);
    return typed_cast(e, complex_binary(e, x->op, left, right, operation), operation,
                      type);
  }
  int shift = x->op == C_TOK_SHIFT_LEFT || x->op == C_TOK_SHIFT_RIGHT;
  CType *operation = shift ? c99_promote(e->m->c, type) : x->b->type;
  uint32_t left = typed_cast(e, old, type, operation);
  uint32_t right = linear_value(e, x->b);
  if (shift) {
    right = typed_cast(e, right, x->b->type, operation);
  }
  return typed_cast(e, typed_binary(e, x->op, left, right, operation), operation, type);
}

static uint32_t linear_assign(Emit *e, CExpr *x) {
  CExpr *target = x->a;
  CType *type = target->type;
  if (target->kind == CX_NAME && linear_slot((CVar *)target->cast)) {
    uint32_t slot = linear_slot((CVar *)target->cast), kind = linear_kind(e, type);
    uint32_t old = x->op == '=' ? 0 : linear_slot_get(e, slot, kind);
    uint32_t updated = linear_combine(e, x, old, type);
    linear_slot_set(e, slot, kind, updated);
    return updated;
  }
  if (target->kind == CX_NAME) {
    CVar *var = (CVar *)target->cast;
    if (var->storage == 0 && !variable_memory(var)) {
      uint32_t updated = linear_combine(e, x, var->reg, type);
      move(e, var->reg, updated);
      return var->reg;
    }
  }
  CMember *member = bit_member(target);
  uint32_t address = linear_address(e, target);
  if (member) {
    uint32_t old = x->op == '=' ? 0 : linear_bit_load(e, address, member);
    return linear_bit_store(e, address, linear_combine(e, x, old, member->type),
                            member);
  }
  if (type->kind == C_RECORD) {
    if (x->b->kind == CX_COMPOUND && static_data(x->b->b)) {
      linear_record(e, address, x->b, type);
    } else {
      linear_copy(e, address, linear_value(e, x->b), type);
    }
    return address;
  }
  uint32_t old = x->op == '=' ? 0 : linear_load(e, address, type);
  uint32_t updated = linear_combine(e, x, old, type);
  linear_store(e, address, updated, type);
  return updated;
}

static uint32_t linear_step(Emit *e, uint32_t v, CType *type, int up) {
  if (c99_is_nonreal(type)) {
    return complex_increment(e, v, type, up);
  }
  if (linear_address_type(type)) {
    return typed_op(e, ZX01_I32, up ? ZX01_ADD : ZX01_SUB, v,
                    linear_word_const(e, (uint32_t)linear_stride(e, type)));
  }
  return typed_increment(e, v, type, up);
}

static uint32_t linear_update(Emit *e, CExpr *target, int up, int postfix) {
  CType *type = target->type;
  if (target->kind == CX_NAME && linear_slot((CVar *)target->cast)) {
    uint32_t slot = linear_slot((CVar *)target->cast), kind = linear_kind(e, type);
    uint32_t old = linear_slot_get(e, slot, kind);
    uint32_t updated = linear_step(e, old, type, up);
    linear_slot_set(e, slot, kind, updated);
    return postfix ? old : updated;
  }
  if (target->kind == CX_NAME) {
    CVar *var = (CVar *)target->cast;
    if (var->storage == 0 && !variable_memory(var)) {
      if (!postfix) {
        move(e, var->reg, linear_step(e, var->reg, type, up));
        return var->reg;
      }
      uint32_t old = fresh(e);
      move(e, old, var->reg);
      move(e, var->reg, linear_step(e, old, type, up));
      return old;
    }
  }
  CMember *member = bit_member(target);
  uint32_t address = linear_address(e, target);
  if (member) {
    uint32_t old = linear_bit_load(e, address, member);
    uint32_t updated =
        linear_bit_store(e, address, linear_step(e, old, type, up), member);
    return postfix ? old : updated;
  }
  uint32_t old = linear_load(e, address, type);
  uint32_t updated = linear_step(e, old, type, up);
  linear_store(e, address, updated, type);
  return postfix ? old : updated;
}

/* A scan may cross a protection boundary. Resolve only the bytes actually
 * read, including the terminator, without probing beyond a bounded scan. */
static uint32_t linear_scan_byte(Emit *e, uint32_t base, uint32_t i) {
  uint32_t at = typed_op(e, ZX01_I32, ZX01_ADD, base, i);
  if (e->m->page_unit) {
    at = linear_view(e, at, 0, NULL);
  }
  return TEMP(e, TYPED_LOAD, ZX_LOAD_U8, at);
}

static uint32_t linear_string_length(Emit *e, uint32_t text) {
  if (!e->m->page_unit) {
    return linear_memory(e, ZX_MEMORY_LENGTH, text, text, text);
  }
  uint32_t i = fresh(e), zero = linear_word_const(e, 0);
  move(e, i, zero);
  uint32_t top = here(e);
  uint32_t byte = linear_scan_byte(e, text, i);
  uint32_t end = EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 1, byte, zero), 0);
  move(e, i, typed_op(e, ZX01_I32, ZX01_ADD, i, linear_word_const(e, 1)));
  EMIT(e, JUMP, top);
  patch(e, end, 1, here(e));
  return i;
}

/* strcmp and strncmp compare unsigned bytes up to the first difference. */
static uint32_t linear_string_compare(Emit *e, uint32_t a, uint32_t b, uint32_t limit) {
  if (!e->m->page_unit) {
    a = linear_view(e, a, 0, NULL);
    b = linear_view(e, b, 0, NULL);
  }
  uint32_t result = fresh(e), i = fresh(e);
  move(e, result, linear_word_const(e, 0));
  move(e, i, linear_word_const(e, 0));
  uint32_t top = here(e);
  uint32_t bounded = 0;
  if (limit) {
    bounded = EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 6, i, limit), 0);
  }
  uint32_t ca = linear_scan_byte(e, a, i);
  uint32_t cb = linear_scan_byte(e, b, i);
  uint32_t differ = EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 0, ca, cb), 0);
  uint32_t end =
      EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 1, ca, linear_word_const(e, 0)), 0);
  move(e, i, typed_op(e, ZX01_I32, ZX01_ADD, i, linear_word_const(e, 1)));
  EMIT(e, JUMP, top);
  patch(e, differ, 1, here(e));
  uint32_t less = typed_compare(e, ZX01_I32, 6, ca, cb);
  uint32_t below = linear_word_const(e, UINT32_MAX), above = linear_word_const(e, 1);
  move(e, result, TEMP(e, TYPED_SELECT, less, below, above));
  patch(e, end, 1, here(e));
  if (bounded) {
    patch(e, bounded, 1, here(e));
  }
  return result;
}

static uint32_t linear_argument(Emit *e, CExpr *args, size_t index, CType *type) {
  CExpr *arg = argument_at(args, index);
  if (!arg) {
    c99_error(e->m->c, e->line, e->m->module->path, "missing builtin argument");
  }
  return typed_cast(e, linear_value(e, arg), arg->type, type);
}

/* Whether a jump is pending in MODULE, as a branch condition. */
static uint32_t jumping(Emit *e, uint32_t module) {
  uint32_t jumping = TEMP(e, GLOBAL_GET, module, SLOT_JUMPING);
  return typed_compare(e, ZX01_I64, 1, jumping, typed_const(e, ZX01_I64, 0));
}

static void set_jumping(Emit *e, uint32_t module, uint32_t pending) {
  EMIT(e, GLOBAL_SET, module, SLOT_JUMPING, typed_const(e, ZX01_I64, pending));
}

/* setjmp saves the frame, the number of this activation and the site in the jmp_buf.
   longjmp unwinds through ordinary returns to that activation: live activations have
   different frames, and the number tells an old one at the same address apart. */
static uint32_t linear_setjmp(Emit *e, CExpr *x) {
  uint32_t buffer = linear_value(e, x->args);
  uint32_t saved[] = {e->frame_reg, e->frame,
                      linear_word_const(e, (uint32_t)(e->continuations.count / 2))};
  if (!e->frame_bytes) {
    e->frame_bytes = 1;
  }
  for (uint32_t i = 0; i < 3; i++) {
    linear_store(e, linear_offset(e, buffer, 4 * i), saved[i], c99_int_type(C_INT));
  }
  uint32_t result = fresh(e);
  move(e, result, linear_word_const(e, 0));
  words_push(&e->continuations, here(e));
  words_push(&e->continuations, result);
  return result;
}

static uint32_t linear_longjmp(Emit *e, CExpr *x) {
  CType *integer = c99_int_type(C_INT);
  uint32_t buffer = linear_value(e, x->args), module = e->m->shared_module;
  CExpr *arg = x->args->next;
  uint32_t value = typed_cast(e, linear_value(e, arg), arg->type, integer);
  for (uint32_t i = 0; i < 3; i++) {
    EMIT(e, GLOBAL_SET, module, SLOT_JUMP_FRAME + i,
         linear_load(e, linear_offset(e, buffer, 4 * i), integer));
  }
  EMIT(e, GLOBAL_SET, module, SLOT_JUMP_VALUE, value);
  set_jumping(e, module, 1);
  words_push(&e->unwind, jump(e));
  return undefined_value(e);
}

static uint32_t linear_intrinsic(Emit *e, CExpr *x, const char *name) {
  const char *op = name + 6;
  if (!strcmp(op, "literal_string")) {
    return linear_text(e, x->args);
  }
  if (!strcmp(op, "copy_words")) {
    CType *word = linear_word();
    uint32_t from = linear_argument(e, x->args, 0, word);
    uint32_t words = linear_argument(e, x->args, 1, word);
    uint32_t bytes = typed_op(e, ZX01_I32, ZX01_SHL, words, linear_word_const(e, 2));
    uint32_t to = linear_memory(e, ZX_MEMORY_ALLOC, bytes, bytes, bytes);
    linear_memory(e, ZX_MEMORY_COPY, to, from, bytes);
    return to;
  }
  if (!strcmp(op, "c_setjmp")) {
    return linear_setjmp(e, x);
  }
  if (!strcmp(op, "c_longjmp")) {
    return linear_longjmp(e, x);
  }
  /* Preserve boxed constants for link-time operations such as kind_parent. */
  double literal;
  CExpr *arg = x->args;
  if (!strcmp(op, "number") && arg && !arg->next &&
      constant_word(arg->kind == CX_CAST && arg->cast->kind == C_DOUBLE ? arg->a : arg,
                    &literal)) {
    return number(e, literal);
  }
  uint32_t v = value_intrinsic(e, x, name);
  if (x->type->kind != C_VALUE) {
    return linear_unbox(e, v, x->type);
  }
  CExpr *boxed = !strcmp(op, "number") ? x->args
                 : !strcmp(op, "box")  ? (x->args ? x->args->next : NULL)
                                       : NULL;
  if (boxed && c99_is_arithmetic(boxed->type)) {
    v = TEMP(e, UNARY, UNARY_POS, v);
  }
  return v;
}

/* Library and ZX value builtins. Returns 0 for an ordinary C function. */
static int linear_builtin(Emit *e, CExpr *x, CVar *var, uint32_t *out) {
  const char *name = var->name;
  /* Keep the addressable SDK definition for indirect calls. A user-defined
   * function with the same spelling must still execute its own body. */
  if (!strcmp(name, "memcmp") && var->function && var->function->is_static &&
      var->function->defined) {
    const char *root = e->frontend->compiler_root;
    const char *file = var->function->file;
    if (root && !strncmp(file, root, strlen(root)) &&
        !strcmp(file + strlen(root), "/src/compiler/frontends/c99/include/string.h")) {
      CType *word = linear_word();
      uint32_t left = linear_argument(e, x->args, 0, word);
      uint32_t right = linear_argument(e, x->args, 1, word);
      uint32_t bytes = linear_argument(e, x->args, 2, word);
      *out = linear_memory(e, ZX_MEMORY_COMPARE, left, right, bytes);
      return 1;
    }
  }
  if (!strcmp(name, "__zxv_decode_utf8") && x->args && !x->args->next) {
    *out = linear_text(e, x->args);
    return 1;
  }
  if (!strcmp(name, "__zxv_string_from_utf8") && x->args && x->args->next &&
      !x->args->next->next) {
    CType *word = linear_word();
    uint32_t address = linear_argument(e, x->args, 0, word);
    uint32_t bytes = linear_argument(e, x->args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_TEXT_BYTES, address, bytes, bytes);
    return 1;
  }
  if (!strcmp(name, "__zxv_bytes_from") && x->args && x->args->next &&
      !x->args->next->next) {
    CType *word = linear_word();
    uint32_t address = linear_argument(e, x->args, 0, word);
    uint32_t bytes = linear_argument(e, x->args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_BYTES, address, bytes, bytes);
    return 1;
  }
  if (!strcmp(name, "__zxv_units_from") && x->args && x->args->next &&
      !x->args->next->next) {
    CType *word = linear_word();
    uint32_t address = linear_argument(e, x->args, 0, word);
    uint32_t count = linear_argument(e, x->args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_UNITS, address, count, count);
    return 1;
  }
  if (!strcmp(name, "__zxv_tree_from") && x->args && x->args->next &&
      !x->args->next->next) {
    CType *word = linear_word();
    uint32_t address = linear_argument(e, x->args, 0, word);
    uint32_t bytes = linear_argument(e, x->args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_TREE, address, bytes, bytes);
    return 1;
  }
  int tree = !strcmp(name, "__zxv_tree_data");
  if ((tree || !strcmp(name, "__zxv_unit_data")) && x->args && x->args->next &&
      x->args->next->next && !x->args->next->next->next) {
    if (x->args->type->kind != C_VALUE) {
      c99_error(e->m->c, x->line, x->file, "%s requires a ZX value", name + 2);
    }
    CType *word = linear_word();
    uint32_t text = linear_value(e, x->args);
    uint32_t address = linear_argument(e, x->args, 1, word);
    uint32_t capacity = linear_argument(e, x->args, 2, word);
    *out = linear_memory(e, tree ? ZX_MEMORY_TREE_DATA : ZX_MEMORY_UNIT_DATA, address,
                         text, capacity);
    return 1;
  }
  if (!strcmp(name, "__zxv_utf8") && x->args && !x->args->next) {
    if (x->args->type->kind != C_VALUE) {
      c99_error(e->m->c, x->line, x->file, "zxv_utf8 requires a ZX value");
    }
    uint32_t text = linear_value(e, x->args);
    *out = linear_memory(e, ZX_MEMORY_UTF8, text, text, text);
    return 1;
  }
  if (!strcmp(name, "__zxv_array_from") && x->args && x->args->next &&
      !x->args->next->next) {
    CType *word = linear_word();
    uint32_t address = linear_argument(e, x->args, 0, word);
    uint32_t count = linear_argument(e, x->args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_ARRAY, address, count, count);
    return 1;
  }
  if (!intrinsic_call(e->m->c, x)) {
    return 0;
  }
  /* Checked C math functions call the underlying typed operation here. */
  if (!strncmp(name, "__c_math_", 9)) {
    name += 9;
  }
  int special = builtin_special(name);
  int math = special == SPECIAL_NONE ? math_builtin(name) : -1;
  CType *word = linear_word(), *real = c99_int_type(C_DOUBLE);
  CExpr *args = x->args;
  switch (special) {
  case SPECIAL_NONE: {
    int operation = float_operation(name);
    if (operation) {
      uint32_t value = linear_argument(e, args, 0, real);
      *out = typed_op(e, ZX01_F64, operation, value, value);
      return 1;
    }
    if (math < 0) {
      c99_error(e->m->c, x->line, x->file,
                "undefined reference to '%s' in portable ZX image", name);
    }
    CWords values = {0};
    for (CExpr *item = args; item; item = item->next) {
      words_push(&values, linear_box(e, linear_value(e, item), item->type));
    }
    uint32_t v = call_closure(e, TEMP(e, BUILTIN, (uint32_t)math), &values);
    words_free(&values);
    *out = linear_unbox(e, v, x->type);
    return 1;
  }
  case SPECIAL_ZX_VALUE:
    *out = linear_intrinsic(e, x, name);
    return 1;
  case SPECIAL_FABS: {
    uint32_t bits =
        typed_convert(e, 9, ZX01_F64, ZX01_I64, linear_argument(e, args, 0, real));
    uint32_t mask = typed_const(e, ZX01_I64, UINT64_MAX >> 1);
    *out = typed_convert(e, 9, ZX01_I64, ZX01_F64,
                         typed_op(e, ZX01_I64, ZX01_BAND, bits, mask));
    return 1;
  }
  case SPECIAL_FMOD: {
    uint32_t y = linear_argument(e, args, 1, real);
    uint32_t x = linear_argument(e, args, 0, real);
    *out = typed_op(e, ZX01_F64, ZX01_FREM, x, y);
    return 1;
  }
  case SPECIAL_MEMCPY:
  case SPECIAL_MEMMOVE:
  case SPECIAL_MEMSET: {
    uint32_t to = linear_argument(e, args, 0, word);
    uint32_t from = linear_argument(e, args, 1, word);
    uint32_t bytes = linear_argument(e, args, 2, word);
    linear_memory(e, special == SPECIAL_MEMSET ? ZX_MEMORY_FILL : ZX_MEMORY_COPY, to,
                  from, bytes);
    *out = to;
    return 1;
  }
  case SPECIAL_STRLEN: {
    uint32_t text = linear_argument(e, args, 0, word);
    uint32_t length = linear_string_length(e, text);
    *out = typed_cast(e, length, word, x->type);
    return 1;
  }
  case SPECIAL_STRCMP:
  case SPECIAL_STRNCMP: {
    uint32_t a = linear_argument(e, args, 0, word);
    uint32_t b = linear_argument(e, args, 1, word);
    uint32_t limit = special == SPECIAL_STRNCMP ? linear_argument(e, args, 2, word) : 0;
    *out = linear_string_compare(e, a, b, limit);
    return 1;
  }
  case SPECIAL_ASSERT_FAIL:
    EMIT(e, THROW, TEMP(e, STRING, name_index(e, "assertion failed")));
    *out = undefined_value(e);
    return 1;
  case SPECIAL_MALLOC: {
    uint32_t bytes = linear_argument(e, args, 0, word);
    *out = linear_memory(e, ZX_MEMORY_ALLOC, bytes, bytes, bytes);
    return 1;
  }
  case SPECIAL_TRIM: {
    uint32_t pad = linear_argument(e, args, 0, word);
    *out = linear_memory(e, ZX_MEMORY_TRIM, pad, pad, pad);
    return 1;
  }
  case SPECIAL_SHA256: {
    uint32_t state = linear_argument(e, args, 0, word);
    uint32_t blocks = linear_argument(e, args, 1, word);
    uint32_t count = linear_argument(e, args, 2, word);
    linear_memory(e, ZX_MEMORY_SHA256, state, blocks, count);
    *out = undefined_value(e);
    return 1;
  }
  case SPECIAL_LIVE_WORDS: {
    uint32_t bounds = linear_argument(e, args, 0, word);
    uint32_t to = linear_argument(e, args, 1, word);
    uint32_t capacity = linear_argument(e, args, 2, word);
    *out = linear_memory(e, ZX_MEMORY_ROOTS, bounds, to, capacity);
    return 1;
  }
  case SPECIAL_FIBER:
  case SPECIAL_FIBER_YIELD: {
    uint32_t zero = linear_word_const(e, 0);
    int yields = special == SPECIAL_FIBER_YIELD;
    *out =
        linear_memory(e, yields ? ZX_MEMORY_YIELD : ZX_MEMORY_FIBER, zero, zero, zero);
    if (yields) {
      *out = undefined_value(e);
    }
    return 1;
  }
  case SPECIAL_FIBER_RESUME: {
    uint32_t number = linear_argument(e, args, 0, word);
    *out = linear_memory(e, ZX_MEMORY_RESUME, number, number, number);
    return 1;
  }
  case SPECIAL_ALLOCATION_SIZE: {
    /* The live length word is part of the ZX allocator, outside the C object. */
    uint32_t pointer = linear_argument(e, args, 0, word);
    uint32_t length = typed_op(e, ZX01_I32, ZX01_SUB, pointer, linear_word_const(e, 4));
    *out = linear_load(e, length, word);
    return 1;
  }
  case SPECIAL_CALLOC: {
    uint32_t count = linear_argument(e, args, 0, word);
    uint32_t size = linear_argument(e, args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_ZEROED, count, size, size);
    return 1;
  }
  case SPECIAL_REALLOC: {
    uint32_t pointer = linear_argument(e, args, 0, word);
    uint32_t bytes = linear_argument(e, args, 1, word);
    *out = linear_memory(e, ZX_MEMORY_RESIZE, pointer, bytes, bytes);
    return 1;
  }
  case SPECIAL_FREE: {
    uint32_t pointer = linear_argument(e, args, 0, word);
    linear_memory(e, ZX_MEMORY_FREE, pointer, pointer, pointer);
    *out = undefined_value(e);
    return 1;
  }
  case SPECIAL_ZX_PRINT:
  case SPECIAL_ZX_SERVICE: {
    CExpr *item = argument_at(args, 0);
    if (!item || argument_count(args) != 1 || item->kind != CX_STRING) {
      c99_error(e->m->c, x->line, x->file, "%s takes one string literal", name);
    }
    uint32_t text = string_index(e, item->text, item->length);
    uint32_t v;
    if (special == SPECIAL_ZX_SERVICE) {
      v = TEMP(e, SERVICE, text);
    } else {
      CWords values = {0};
      words_push(&values, TEMP(e, STRING, text));
      v = call_closure(e, TEMP(e, BUILTIN, ZX_BUILTIN_PRINT), &values);
      words_free(&values);
    }
    *out = linear_unbox(e, v, x->type);
    return 1;
  }
  default:
    linear_unsupported(e, x, name);
  }
}

/* After a call into a file that keeps its own pending jump: take over a jump that
 * left it. One of this file's own jumps can only have started in a callback, and
 * the called file did not notice it. */
static void separate_jump(Emit *e, const C99 *callee) {
  uint32_t none = EMIT(e, BRANCH, jumping(e, e->m->shared_module), 0);
  uint32_t text = name_index(e, "longjmp cannot cross a file of another package");
  EMIT(e, THROW, TEMP(e, STRING, text));
  patch(e, none, 1, here(e));
  int64_t module = jump_module(e->frontend, callee);
  if (module < 0) {
    return;
  }
  uint32_t normal = EMIT(e, BRANCH, jumping(e, (uint32_t)module), 0);
  for (uint32_t slot = SLOT_JUMP_FRAME; slot <= SLOT_JUMP_VALUE; slot++) {
    EMIT(e, GLOBAL_SET, e->m->shared_module, slot,
         TEMP(e, GLOBAL_GET, (uint32_t)module, slot));
  }
  set_jumping(e, e->m->shared_module, 1);
  set_jumping(e, (uint32_t)module, 0);
  words_push(&e->unwind, jump(e));
  patch(e, normal, 1, here(e));
}

static int leaf_builtin(const char *name) {
  static const char *const operations[] = {"fabs",
                                           "__zxv_same",
                                           "__zxv_equal",
                                           "__zxv_number",
                                           "__zxv_as_number",
                                           "__zxv_boolean",
                                           "__zxv_truth",
                                           "__zxv_undefined",
                                           "__zxv_null",
                                           "__zxv_typeof",
                                           "__zxv_value_type",
                                           "__zxv_is_number",
                                           "__zxv_is_array",
                                           "__zxv_is_string",
                                           "__zxv_is_bytes",
                                           "__zxv_is_closure",
                                           "__zxv_get",
                                           "__zxv_length"};
  for (size_t i = 0; i < sizeof operations / sizeof *operations; i++) {
    if (!strcmp(name, operations[i])) {
      return 1;
    }
  }
  return 0;
}

enum { LEAF_CALLS = 1, LEAF_LOADS = 2, LEAF_CHAIN = 4 };

static CExpr *little_endian_word(CExpr *x);

/* Short scalar expressions can use their already converted argument registers
 * directly. Admit only read-only operands and primitive operations so there is
 * no frame, recursive expansion or hidden write to an argument. */
static int leaf_expression(CExpr *x, int *budget, int options) {
  if (!x || --*budget < 0) {
    return 0;
  }
  switch (x->kind) {
  case CX_INT:
  case CX_FLOAT:
    return 1;
  case CX_NAME:
    return !((CVar *)x->cast)->is_global && !((CVar *)x->cast)->storage &&
           !variable_memory((CVar *)x->cast);
  case CX_MEMBER:
    /* Check each link back to the argument, including volatile pointers
     * and pointed-to objects. Page and view hooks can call user code. */
    return (options & LEAF_LOADS) && x->op &&
           (x->a->kind == CX_NAME ||
            ((options & LEAF_CHAIN) && x->a->kind == CX_MEMBER)) &&
           x->a->type->kind == C_POINTER &&
           !(x->a->type->base->qualifiers & C_QUAL_VOLATILE) &&
           !(x->type->qualifiers & C_QUAL_VOLATILE) && !linear_aggregate(x->type) &&
           !bit_member(x) && leaf_expression(x->a, budget, options);
  case CX_CAST:
    return leaf_expression(x->a, budget, options);
  case CX_UNARY:
    return (x->op == '!' || x->op == '-' || x->op == '+' || x->op == '~') &&
           leaf_expression(x->a, budget, options);
  case CX_BINARY:
    /* Nested field comparisons can feed the caller's condition directly.
     * Plain chains were slower inline in the interpreter's read loop. */
    if ((x->a->kind == CX_MEMBER || x->b->kind == CX_MEMBER) &&
        typed_comparison(x->op)) {
      return leaf_expression(x->a, budget,
                             x->a->kind == CX_MEMBER ? options | LEAF_CHAIN
                                                     : options) &&
             leaf_expression(x->b, budget,
                             x->b->kind == CX_MEMBER ? options | LEAF_CHAIN : options);
    }
    /* A recognized word assembles into one checked load. Its base must
     * itself be a read-only argument, just as for a direct field read. */
    if (x->op == '|' && (options & LEAF_LOADS)) {
      CExpr *base = little_endian_word(x);
      if (base) {
        return leaf_expression(base, budget, options);
      }
    }
    /* Keep a trapping integer division in its own source frame. Constant
       nonzero divisors still qualify for the short arithmetic path. */
    if ((x->op == '/' || x->op == '%') && c99_is_integer(x->type) &&
        (x->b->kind != CX_INT || !x->b->integer)) {
      return 0;
    }
    /* fall through */
  case CX_LOGICAL:
    return leaf_expression(x->a, budget, options) &&
           leaf_expression(x->b, budget, options);
  case CX_CONDITIONAL:
    return leaf_expression(x->a, budget, options) &&
           leaf_expression(x->b, budget, options) &&
           leaf_expression(x->c, budget, options);
  case CX_CALL:
    if (!(options & LEAF_CALLS) || x->a->kind != CX_NAME ||
        ((CVar *)x->a->cast)->type->kind != C_FUNCTION ||
        ((CVar *)x->a->cast)->function || !leaf_builtin(x->a->text)) {
      return 0;
    }
    for (CExpr *arg = x->args; arg; arg = arg->next) {
      if (!leaf_expression(arg, budget, options)) {
        return 0;
      }
    }
    return 1;
  default:
    return 0;
  }
}

static CExpr *scalar_leaf(CFn *fn, int options) {
  if (!fn->is_static || !fn->body || fn->body->kind != CS_BLOCK || fn->type->variadic ||
      fn->type->param_count > 3 || fn->type->base->kind == C_RECORD ||
      fn->type->base->kind == C_VOID) {
    return NULL;
  }
  size_t count = 0;
  for (CVar *p = fn->params; p; p = p->next) {
    if (variable_memory(p) || p->type->qualifiers & C_QUAL_VOLATILE) {
      return NULL;
    }
    count++;
  }
  if (count != fn->type->param_count) {
    return NULL;
  }
  CStmt *body = fn->body->list;
  /* Leave room for integer promotions in short conditional expressions. */
  int budget = 24;
  if (!body || body->next || body->kind != CS_RETURN ||
      !leaf_expression(body->expr, &budget, options)) {
    return NULL;
  }
  return body->expr;
}

/* During whole-program discovery, propagate possible nonlocal returns from
 * unknown calls and longjmp to their callers. A missing proof always keeps
 * the dispatcher. */
typedef struct CJumpFlow CJumpFlow;

typedef struct CCaller {
  CJumpFlow *flow;
  struct CCaller *next;
} CCaller;

struct CJumpFlow {
  CCaller *callers;
  CJumpFlow *next;
  int may_jump;
};

static CFn *named_function(C99 *c, CVar *var);
static void linear_return(Emit *e, CExpr *expr);

#include "inline.h"

/* A numeric entry returns an exact signed or unsigned word as a double.
 * Forward that register when the next statement immediately passes the
 * assigned local to another entry with the same interpretation. No write,
 * label or scope exit may intervene. Keep the word if another use needs it. */
static uint32_t number_argument(Emit *e, uint32_t v, CType *parameter) {
  if (e->forward_at && e->forward_at == here(e)) {
    ZxInstruction *convert = &e->out->code[e->forward_at - 2];
    const ZxInstruction *store = convert + 1;
    if (convert->op == ZX_OP_TYPED_CONVERT && store->op == ZX_OP_MOVE &&
        store->args[0] == v && store->args[1] == convert->args[0] &&
        convert->args[1] == (parameter->is_unsigned ? 6u : 5u)) {
      /* The exact result cannot trap on conversion. The total word mode
       * lets normal liveness discard the conversion when the store dies. */
      convert->args[1] = 10;
      return convert->args[4];
    }
  }
  return typed_cast(e, v, parameter, c99_int_type(C_DOUBLE));
}

static uint32_t linear_call(Emit *e, CExpr *x) {
  CExpr *callee = x->a;
  CType *signature =
      callee->type->kind == C_POINTER ? callee->type->base : callee->type;
  CFn *direct = NULL;
  SourceModule *owner = e->m->module;
  uint32_t place = e->record_at;
  e->record_at = 0;
  if (callee->kind == CX_NAME && ((CVar *)callee->cast)->type->kind == C_FUNCTION) {
    CVar *var = (CVar *)callee->cast;
    uint32_t result;
    if (linear_builtin(e, x, var, &result)) {
      e->record_at = place;
      return result;
    }
    direct = var->function;
    if (!direct) {
      direct = linked_function(e->m->c, var->name, var->type, &owner);
    }
    if (!direct) {
      c99_error(e->m->c, x->line, x->file,
                "undefined reference to '%s' in portable ZX image", var->name);
    }
    if (direct->reads_arguments) {
      c99_error(e->m->c, x->line, x->file,
                "'%s' uses zxv_arguments: call it as a ZX value", var->name);
    }
  }
  CType *result = signature->base;
  int sret = result->kind == C_RECORD;
  e->record_at = place;
  uint32_t destination = sret ? record_place(e, result) : 0;
  CObject returned = {0};
  /* Both call forms take a callee, an optional result address, the fixed
   * arguments and at most one pointer to the variadic argument area. */
  uint32_t local[24];
  if (signature->param_count > SIZE_MAX / sizeof *local / SPLIT_FIELDS - 3) {
    zx_error("too many call arguments");
  }
  size_t capacity =
      1 + sret + signature->param_count * SPLIT_FIELDS + !!signature->variadic;
  uint32_t *words = capacity <= sizeof local / sizeof *local
                        ? local
                        : resize_array(NULL, capacity, sizeof *words);
  size_t count = 0;
  if (direct) {
    /* With data-only startup, no ordinary C call can precede completion
     * of module initialization. Static address and closure references
     * still go through their owning modules. */
    if (owner != e->m->module && (!e->m->data_startup || !e->fn->body)) {
      linear_unit_base(e, owner->c99);
    }
    words[count++] = direct->typed_index;
  } else {
    words[count++] = linear_value(e, callee);
  }
  int options = (e->m->nonlocal_jumps ? 0 : LEAF_CALLS) |
                (e->m->view_unit || e->m->page_unit ? 0 : LEAF_LOADS);
  CExpr *leaf = direct && owner == e->m->module ? scalar_leaf(direct, options) : NULL;
  int body = !leaf && owner == e->m->module && inlines(e, direct);
  int fields_returned = sret && !body && direct && splits_result(e, direct, &returned);
  if (sret && !fields_returned) {
    words[count++] = direct ? destination : linear_box(e, destination, linear_word());
  }
  /* A call-free scalar expression cannot initiate a longjmp. Keep the normal
   * dispatcher for operations that could run a user callback. */
  int split = !leaf && !body && direct && splits_records(e, direct);
  CExpr *item = x->args;
  for (size_t i = 0; item && i < signature->param_count; ++i, item = item->next) {
    CType *parameter = signature->params[i];
    uint32_t v = linear_value(e, item);
    CObject fields;
    if (split && split_record(e, parameter, &fields)) {
      count += field_values(e, v, &fields, words + count);
      continue;
    }
    if (parameter->kind == C_RECORD && !new_record(item)) {
      uint32_t copy = linear_frame(e, parameter);
      linear_copy(e, copy, v, parameter);
      v = copy;
    } else if (parameter->kind != C_RECORD) {
      v = typed_cast(e, v, item->type, parameter);
    }
    words[count++] = !direct                         ? linear_abi_box(e, v, parameter)
                     : direct->number_entry && !body ? number_argument(e, v, parameter)
                                                     : v;
  }
  if (signature->variadic) {
    /* Each argument starts at an eight-byte boundary, as stdarg.h expects. */
    size_t bytes = 0;
    for (CExpr *arg = item; arg; arg = arg->next) {
      bytes += (c99_sizeof(e->m->c, arg->type) + 7) & ~(size_t)7;
    }
    CType *buffer = c99_new_type(e->m->c, C_ARRAY);
    buffer->base = c99_int_type(C_ULLONG);
    buffer->count = bytes ? bytes / 8 : 1;
    uint32_t base = linear_frame(e, buffer);
    size_t offset = 0;
    for (; item; item = item->next) {
      uint32_t value = linear_value(e, item);
      linear_store(e, linear_offset(e, base, offset), value, item->type);
      offset += (c99_sizeof(e->m->c, item->type) + 7) & ~(size_t)7;
    }
    words[count++] = direct ? base : linear_box(e, base, linear_word());
  }
  uint32_t value;
  if (count != signature->param_count + 1) {
    leaf = NULL;
  }
  if (body) {
    value = inline_call(e, direct, words + 1 + sret, destination);
  } else if (leaf) {
    uint32_t saved[3];
    size_t i = 0;
    for (CVar *p = direct->params; p; p = p->next) {
      saved[i] = p->reg;
      p->reg = words[++i];
    }
    value = typed_cast(e, linear_value(e, leaf), leaf->type, result);
    if (value < e->reserved) {
      uint32_t copy = fresh(e);
      move(e, copy, value);
      value = copy;
    }
    i = 0;
    for (CVar *p = direct->params; p; p = p->next) {
      p->reg = saved[i++];
    }
  } else {
    if (direct && sret && !fields_returned) {
      words_push(&e->record_calls, here(e));
      words_push(&e->record_calls, (uint32_t)c99_sizeof(e->m->c, result));
    }
    value = temporary(e, direct ? ZX_OP_DIRECT : ZX_OP_CALL, words, count);
    if (direct &&
        (result->kind == C_INT || result->kind == C_UINT || result->kind == C_DOUBLE)) {
      e->scalar_call = here(e);
    }
    if (direct && direct->number_entry) {
      if (result->kind == direct->type->base->kind) {
        e->number_call = here(e);
      }
      value = typed_cast(e, value, c99_int_type(C_DOUBLE), result);
    } else if (!direct && !sret) {
      value = linear_abi_unbox(e, value, result);
    }
  }
  if (words != local) {
    free(words);
  }
  if (!leaf && !body && e->m->nonlocal_jumps && e->fn->body &&
      (!direct || !direct->jump_flow || direct->jump_flow->may_jump ||
       e->m->view_unit || e->m->page_unit || e->m->alt_unit)) {
    if (direct && separate_files(e->m->c, owner->c99)) {
      separate_jump(e, owner->c99);
    } else if (direct && never_returns(e->m->c, direct, 4)) {
      words_push(&e->unwind, jump(e));
      return sret ? destination : value;
    }
    uint32_t normal = EMIT(e, BRANCH, jumping(e, e->m->shared_module), 0);
    words_push(&e->unwind, jump(e));
    patch(e, normal, 1, here(e));
  }
  if (fields_returned) {
    store_result(e, destination, &returned, value);
  }
  return sret ? destination : value;
}

static uint32_t linear_name(Emit *e, CVar *var) {
  if (var->type->kind == C_FUNCTION) {
    return linear_function(e, var);
  }
  if (linear_slot(var)) {
    return linear_slot_get(e, linear_slot(var), linear_kind(e, var->type));
  }
  if (var->storage == 0 && !variable_memory(var)) {
    return var->reg;
  }
  return linear_load(e, linear_variable(e, var), var->type);
}

/* Expression kinds whose linear lowering differs from scalar typed code.
   Returns 0 when the scalar rules apply unchanged. */
static CStatic *linear_literal(Emit *e, CExpr *x) {
  CStatic *s = static_intern_string(e->m, x);
  s->used = 1;
  if (e->initializing_table) {
    CStaticRef *use = source_alloc(&e->frontend->arena, sizeof *use);
    *use = (CStaticRef){s, e->initializing_table->literals};
    e->initializing_table->literals = use;
  } else {
    static_user(s, e->index);
  }
  return s;
}

/* Recognize unsigned little-endian byte assembly. ZX loads accept unaligned
 * addresses. Keep individual accesses when hooks or volatile reads are visible. */
static CExpr *little_endian_word(CExpr *x) {
  CExpr *base = NULL;
  for (int i = 3; i >= 0; i--) {
    CExpr *part = x;
    if (i) {
      if (x->kind != CX_BINARY || x->op != '|' || x->type->kind != C_UINT) {
        return NULL;
      }
      part = x->b;
      x = x->a;
      if (part->kind != CX_BINARY || part->op != C_TOK_SHIFT_LEFT ||
          part->b->kind != CX_INT || part->b->integer != (unsigned)i * 8) {
        return NULL;
      }
      part = part->a;
    }
    if (part->kind != CX_CAST || part->type->kind != C_UINT) {
      return NULL;
    }
    CExpr *byte = part->a;
    if (byte->kind != CX_INDEX || byte->type->kind != C_UCHAR ||
        (byte->type->qualifiers & C_QUAL_VOLATILE) || byte->b->kind != CX_INT ||
        byte->b->integer != (unsigned)i || byte->a->kind != CX_NAME ||
        byte->a->type->kind != C_POINTER ||
        (byte->a->type->qualifiers & C_QUAL_VOLATILE) ||
        (base && base->cast != byte->a->cast)) {
      return NULL;
    }
    base = byte->a;
  }
  return base;
}

static int linear_special(Emit *e, CExpr *x, uint32_t *out) {
  switch (x->kind) {
  case CX_STRING: {
    CStatic *s = linear_literal(e, x);
    *out = linear_offset(e, linear_unit_base(e, NULL), s->offset);
    return 1;
  }
  case CX_CALL:
    *out = linear_call(e, x);
    return 1;
  case CX_INDEX:
  case CX_MEMBER: {
    CMember *member = bit_member(x);
    uint32_t address = linear_address(e, x);
    *out = member ? linear_bit_load(e, address, member)
                  : linear_load(e, address, linear_object(x));
    return 1;
  }
  case CX_COMPOUND: {
    uint32_t address = linear_address(e, x);
    *out = linear_load(e, address, x->cast);
    return 1;
  }
  case CX_ASSIGN:
    *out = linear_assign(e, x);
    return 1;
  case CX_POSTFIX:
    *out = linear_update(e, x->a, x->op == C_TOK_INCREMENT, 1);
    return 1;
  case CX_UNARY:
    if (x->op == C_TOK_INCREMENT || x->op == C_TOK_DECREMENT) {
      *out = linear_update(e, x->a, x->op == C_TOK_INCREMENT, 0);
      return 1;
    }
    if (x->op == '&') {
      *out = x->a->type->kind == C_FUNCTION ? linear_value(e, x->a)
                                            : linear_address(e, x->a);
      return 1;
    }
    if (x->op == '*') {
      uint32_t pointer = linear_value(e, x->a);
      CType *object = linear_object(x);
      *out = object->kind == C_FUNCTION ? pointer : linear_load(e, pointer, object);
      return 1;
    }
    if (c99_is_nonreal(x->a->type) && (x->op == '-' || x->op == '+' || x->op == '!')) {
      uint32_t v = linear_value(e, x->a);
      if (x->op == '!') {
        uint32_t truth = typed_cast(e, v, x->a->type, c99_int_type(C_BOOL));
        *out = typed_op(e, ZX01_I32, ZX01_XOR, truth, linear_word_const(e, 1));
      } else if (x->op == '-') {
        uint32_t real = TEMP(e, UNARY, UNARY_NEG, component(e, v, "real"));
        uint32_t imag = TEMP(e, UNARY, UNARY_NEG, component(e, v, "imag"));
        *out = complex_value(e, x->type, real, imag);
      } else {
        *out = v;
      }
      return 1;
    }
    if (x->op == '!' && linear_dynamic(x->a->type)) {
      uint32_t truth = linear_dynamic_truth(e, linear_value(e, x->a));
      *out = typed_op(e, ZX01_I32, ZX01_XOR, truth, linear_word_const(e, 1));
      return 1;
    }
    return 0;
  case CX_BINARY:
    if (x->op == '|' && !e->m->view_unit && !e->m->page_unit) {
      CExpr *base = little_endian_word(x);
      if (base) {
        *out = linear_load(e, linear_value(e, base), x->type);
        return 1;
      }
    }
    if (c99_is_nonreal(x->a->type) || c99_is_nonreal(x->b->type)) {
      if ((x->op == '*' || x->op == '/') &&
          (c99_is_imaginary(x->a->type) || c99_is_imaginary(x->b->type))) {
        /* Direct coefficient arithmetic avoids squaring a divisor and
         * multiplying infinities by the implicit positive zero. */
        int li = c99_is_imaginary(x->a->type), ri = c99_is_imaginary(x->b->type);
        CType *real = c99_int_type(C_DOUBLE);
        uint32_t a = linear_value(e, x->a), b = linear_value(e, x->b);
        a = li ? linear_part(e, a, "imag") : typed_cast(e, a, x->a->type, real);
        b = ri ? linear_part(e, b, "imag") : typed_cast(e, b, x->b->type, real);
        uint32_t value =
            typed_op(e, ZX01_F64, x->op == '*' ? ZX01_MUL : ZX01_DIV, a, b);
        if (ri && (li == (x->op == '*'))) {
          value = typed_op(e, ZX01_F64, ZX01_MUL, value, number(e, -1.0));
        }
        *out = c99_is_imaginary(x->type)
                   ? complex_value(e, x->type, number(e, 0.0), value)
                   : typed_cast(e, value, real, x->type);
        return 1;
      }
      CType *type = c99_is_nonreal(x->a->type) ? x->a->type : x->b->type;
      uint32_t a = typed_cast(e, linear_value(e, x->a), x->a->type, type);
      uint32_t b = typed_cast(e, linear_value(e, x->b), x->b->type, type);
      uint32_t v = complex_binary(e, x->op, a, b, type);
      *out = typed_comparison(x->op) ? linear_unbox(e, v, c99_int_type(C_INT)) : v;
      return 1;
    }
    if (!linear_pointer_operands(x)) {
      return 0;
    }
    *out = linear_binary(e, x);
    return 1;
  case CX_ATOMIC_LOAD:
  case CX_ATOMIC_STORE:
  case CX_ATOMIC_FETCH:
  case CX_ATOMIC_UPDATE:
  case CX_ATOMIC_EXCHANGE:
  case CX_ATOMIC_COMPARE: {
    /* ZX linear memory belongs to one thread. Evaluate each operand once,
     * before reading the object, and preserve its original value for fetch. */
    CType *object = x->a->type->base;
    uint32_t address = linear_value(e, x->a);
    uint32_t expected = x->c ? linear_value(e, x->c) : 0;
    uint32_t value = x->b ? linear_value(e, x->b) : 0;
    if (x->kind == CX_ATOMIC_STORE) {
      linear_store(e, address, value, object);
      *out = value;
      return 1;
    }
    uint32_t old = linear_load(e, address, object);
    *out = old;
    if (x->kind == CX_ATOMIC_COMPARE) {
      uint32_t equal =
          typed_binary(e, C_TOK_EQUAL, old, linear_load(e, expected, object), object);
      *out = typed_truth(e, equal);
      uint32_t failed = EMIT(e, BRANCH, equal, 0);
      linear_store(e, address, value, object);
      uint32_t done = jump(e);
      patch(e, failed, 1, here(e));
      linear_store(e, expected, old, object);
      patch(e, done, 0, here(e));
    } else if (x->kind != CX_ATOMIC_LOAD) {
      if (x->kind == CX_ATOMIC_FETCH || x->kind == CX_ATOMIC_UPDATE) {
        value = typed_binary(e, x->op, old, value, object);
        if (x->kind == CX_ATOMIC_UPDATE) {
          *out = typed_narrow(e, value, object);
        }
      }
      linear_store(e, address, value, object);
    }
    return 1;
  }
  case CX_FRAME_ADDRESS:
    /* Even a register-only function needs a distinct live activation. */
    if (!e->frame_reg) {
      linear_unsupported(e, x, "a frame address outside a function");
    }
    if (!e->frame_bytes) {
      e->frame_bytes = 1;
    }
    *out = e->frame_reg;
    return 1;
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE: {
    size_t value =
        x->kind == CX_SIZEOF_TYPE ? c99_sizeof(e->m->c, x->cast) : c99_align(x->cast);
    *out = typed_integer(e, x->type, value);
    return 1;
  }
  default:
    return 0;
  }
}

static uint32_t linear_value(Emit *e, CExpr *x) {
  return typed_value(e, x);
}

/* ORs of int flags have no intermediate narrowing or runtime effects. */
static int table_integer(C99 *c, CExpr *expr, uint64_t *value) {
  if (expr->kind == CX_BINARY && expr->op == '|' && expr->type->kind == C_INT &&
      expr->a->type->kind == C_INT && expr->b->type->kind == C_INT) {
    uint64_t a, b;
    if (table_integer(c, expr->a, &a) && table_integer(c, expr->b, &b)) {
      *value = a | b;
      return 1;
    }
    return 0;
  }
  return c99_integer_literal(c, expr, value);
}

/* Encode dense tables in the same little-endian layout as linear stores.
 * Leave other expressions, relocations and unusual layouts to linear_init. */
static int table_bytes(C99 *c, CType *type, CExpr *init, unsigned char *out,
                       size_t size, size_t *padding) {
  uint64_t value;
  if (c99_is_integer(type) && type->kind != C_BOOL && size <= 8 &&
      table_integer(c, init, &value)) {
    for (size_t i = 0; i < size; i++) {
      out[i] = (unsigned char)(value >> (8 * i));
    }
    return 1;
  }
  if (type->kind == C_ARRAY && padding) {
    CExpr *string = c99_string_initializer(type, init);
    if (string && string->length <= size) {
      /* The zeroed row supplies the terminator and any padding. */
      *padding += size - string->length;
      memcpy(out, string->text, string->length);
      return 1;
    }
  }
  if (init->kind != CX_INITIALIZER) {
    return 0;
  }
  if (type->kind == C_ARRAY) {
    size_t stride = c99_sizeof(c, type->base);
    for (CExpr *v = init->args; v; v = v->next) {
      if (!stride || stride > size ||
          !table_bytes(c, type->base, v, out, stride, padding)) {
        return 0;
      }
      out += stride;
      size -= stride;
    }
    return 1;
  }
  if (type->kind != C_RECORD || type->record->is_union) {
    return 0;
  }
  CMember *field = type->record->members;
  for (CExpr *v = init->args; v; v = v->next, field = field->next) {
    if (!field || !field->name || field->bit_field || field->offset >= size) {
      return 0;
    }
    size_t width = c99_sizeof(c, field->type);
    if (width > size - field->offset ||
        !table_bytes(c, field->type, v, out + field->offset, width, padding)) {
      return 0;
    }
  }
  return 1;
}

/* Store string addresses relative to the module until its static block has
 * been allocated. Only pack complete rows with the same pointer columns.
 * Validate the whole table before recording any linker dependencies. */
static int string_rows(Emit *e, CType *row, CExpr *items, size_t stride,
                       unsigned char *bytes) {
  C99 *c = e->m->c;
  if (row->kind != C_POINTER && (row->kind != C_RECORD || row->record->is_union)) {
    return 0;
  }
  for (CExpr *item = items; item; item = item->next, bytes += stride) {
    CMember *field = NULL;
    CExpr *value = item;
    if (row->kind == C_RECORD) {
      if (item->kind != CX_INITIALIZER) {
        return 0;
      }
      field = row->record->members;
      value = item->args;
    }
    do {
      if (!value || (field && (!field->name || field->bit_field))) {
        return 0;
      }
      CType *t = field ? field->type : row;
      size_t offset = field ? field->offset : 0, width = c99_sizeof(c, t);
      if (offset >= stride || width > stride - offset) {
        return 0;
      }
      if (t->kind == C_POINTER) {
        if (t->base->kind != C_CHAR || width < 4) {
          return 0;
        }
        CExpr *literal =
            value->kind == CX_CAST && value->type->kind == C_POINTER ? value->a : value;
        if (!(literal->kind == CX_INT && literal->integer == 0) &&
            !(value->kind == CX_STRING && value->type->base->kind == C_CHAR)) {
          return 0;
        }
      } else if (!c99_is_integer(t) ||
                 !table_bytes(c, t, value, bytes + offset, width, NULL)) {
        return 0;
      }
      if (!field) {
        break;
      }
      field = field->next;
      value = value->next;
    } while (field);
    if (row->kind == C_RECORD && value) {
      return 0;
    }
  }
  return 1;
}

static void relocate_strings(Emit *e, uint32_t at, CType *row, CExpr *items,
                             size_t stride, size_t size, unsigned char *bytes) {
  CMember *fields = row->kind == C_RECORD ? row->record->members : NULL;
  unsigned char *dest = bytes;
  int nullable = 0;
  for (CExpr *item = items; item; item = item->next, dest += stride) {
    CMember *field = fields;
    CExpr *value = fields ? item->args : item;
    do {
      if (!field || field->type->kind == C_POINTER) {
        /* Offset zero can name a real string. UINT32_MAX cannot be the
         * start of a terminated string inside a portable static block. */
        uint32_t relative = UINT32_MAX;
        if (value->kind == CX_STRING) {
          relative = linear_literal(e, value)->offset;
        } else {
          nullable = 1;
        }
        size_t offset = field ? field->offset : 0;
        for (size_t i = 0; i < 4; i++) {
          dest[offset + i] = (unsigned char)(relative >> (8 * i));
        }
      }
      value = value->next;
      field = field ? field->next : NULL;
    } while (field);
  }
  uint32_t data = byte_string(e, (const char *)bytes, size, 0);
  linear_memory(e, ZX_MEMORY_DATA, at, data, at);
  uint32_t cursor = fresh(e), end = linear_offset(e, at, size);
  move(e, cursor, at);
  uint32_t top = here(e);
  CMember *field = fields;
  do {
    if (!field || field->type->kind == C_POINTER) {
      uint32_t slot = linear_offset(e, cursor, field ? field->offset : 0);
      uint32_t offset = TEMP(e, TYPED_LOAD, ZX_LOAD_I32, slot);
      uint32_t address = typed_op(e, ZX01_I32, ZX01_ADD, e->static_reg, offset);
      if (nullable) {
        uint32_t missing =
            typed_compare(e, ZX01_I32, 0, offset, linear_word_const(e, UINT32_MAX));
        address = TEMP(e, TYPED_SELECT, missing, linear_word_const(e, 0), address);
      }
      linear_store(e, slot, address, field ? field->type : row);
    }
    field = field ? field->next : NULL;
  } while (field);
  move(e, cursor, linear_offset(e, cursor, stride));
  EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 0, cursor, end), top);
}

static int linear_table(Emit *e, uint32_t at, CType *type, CExpr *init) {
  if (type->kind != C_ARRAY || !init || init->kind != CX_INITIALIZER || !init->args ||
      !init->args->next) {
    return 0;
  }
  size_t size = c99_sizeof(e->m->c, type);
  if (size < 256 || size > 16 * 1024 * 1024) {
    return 0;
  }
  /* Do not turn an implicit zero-filled tail into a large literal. */
  size_t count = 0;
  for (CExpr *item = init->args; item; item = item->next) {
    count++;
  }
  if (count != type->count) {
    return 0;
  }
  unsigned char *bytes = calloc(size, 1);
  /* Sparse character arrays are smaller as individual literal copies. */
  size_t padding = 0;
  int packed = bytes && table_bytes(e->m->c, type, init, bytes, size, &padding) &&
               padding <= count * 32 + size / 16;
  if (packed) {
    uint32_t data = byte_string(e, (const char *)bytes, size, 0);
    linear_memory(e, ZX_MEMORY_DATA, at, data, at);
  } else if (bytes && count >= 16 &&
             string_rows(e, type->base, init->args, size / count, bytes)) {
    relocate_strings(e, at, type->base, init->args, size / count, size, bytes);
    packed = 1;
  }
  free(bytes);
  return packed;
}

static void linear_init(Emit *e, uint32_t base, CType *type, CExpr *init) {
  if (!init) {
    return;
  }
  CExpr *string = c99_string_initializer(type, init);
  if (string) {
    size_t unit = c99_width(type->base);
    size_t bytes = type->count * unit;
    if (string->length > bytes) {
      c99_error(e->m->c, string->line, string->file,
                "string initializer exceeds the array");
    }
    uint32_t data =
        byte_string(e, string->text, string->length, string->length < bytes ? unit : 0);
    linear_memory(e, ZX_MEMORY_DATA, base, data, base);
    return;
  }
  if (!linear_aggregate(type)) {
    while (init->kind == CX_INITIALIZER) {
      if (!init->args || init->args->next || init->args->kind == CX_DESIGNATED) {
        c99_error(e->m->c, init->line, init->file,
                  "scalar requires a single initializer");
      }
      init = init->args;
    }
    linear_store(e, base, typed_cast(e, linear_value(e, init), init->type, type), type);
    return;
  }
  if (init->kind != CX_INITIALIZER) {
    if (type->kind == C_RECORD) {
      linear_record(e, base, init, type);
      return;
    }
    c99_error(e->m->c, init->line, init->file,
              "aggregate initializers require a brace list (documented limitation)");
  }
  /* {0} zero-initializes any aggregate, whose storage is already zero. */
  if (init->args && !init->args->next && init->args->kind == CX_INT &&
      init->args->integer == 0) {
    return;
  }
  size_t position = 0;
  CMember *cursor = type->kind == C_RECORD ? type->record->members : NULL;
  uint32_t watermark = e->registers;
  for (CExpr *item = init->args; item; item = item->next) {
    CExpr *value = item;
    CMember *member = NULL;
    if (item->kind == CX_DESIGNATED && !item->text) {
      if (type->kind != C_ARRAY) {
        c99_error(e->m->c, item->line, item->file,
                  "array designator requires an array");
      }
      position = (size_t)item->integer;
      value = item->c;
      if (position >= type->count && type->count) {
        c99_error(e->m->c, item->line, item->file,
                  "array designator index %zu exceeds the array", position);
      }
    } else if (item->kind == CX_DESIGNATED) {
      if (type->kind != C_RECORD) {
        c99_error(e->m->c, item->line, item->file,
                  "member designator requires a struct");
      }
      for (CMember *scan = type->record->fields; scan; scan = scan->next) {
        if (scan->name && !strcmp(scan->name, item->text)) {
          member = scan;
          break;
        }
      }
      if (!member) {
        c99_error(e->m->c, item->line, item->file, "no member named %s", item->text);
      }
      value = item->c;
    } else if (type->kind == C_RECORD) {
      member = cursor;
      while (member && !member->name && member->bit_field) {
        member = member->next;
      }
      if (!member) {
        c99_error(e->m->c, item->line, item->file, "too many initializers");
      }
    }
    if (member) {
      cursor = member->next;
      uint32_t at = linear_offset(e, base, member->offset);
      if (member->bit_field) {
        linear_bit_store(
            e, at, typed_cast(e, linear_value(e, value), value->type, member->type),
            member);
      } else {
        linear_init(e, at, member->type, value);
      }
    } else {
      if (type->count && position >= type->count) {
        c99_error(e->m->c, item->line, item->file, "too many initializers");
      }
      size_t stride = c99_sizeof(e->m->c, type->base);
      linear_init(e, linear_offset(e, base, position * stride), type->base, value);
    }
    clear_above(e, watermark);
    if (item->kind != CX_DESIGNATED || !item->text) {
      position++;
    }
  }
}

static void linear_declare(Emit *e, CVar *var) {
  /* The unwind dispatcher joins calls before and after a declaration. Only
   * the frame base dominates every such edge. Keep locals in that frame and
   * derive their addresses at use, including after a longjmp. */
  if (e->fn->saves_context) {
    size_t offset = linear_frame_offset(e, var->type);
    if (offset > INT_MAX) {
      c99_error(e->m->c, var->line, var->file,
                "automatic frame exceeds the portable address range");
    }
    var->slot = (int)offset;
  }
  var->reg = fresh(e);
  if (!variable_memory(var)) {
    move(e, var->reg,
         var->init
             ? typed_cast(e, linear_value(e, var->init), var->init->type, var->type)
             : linear_zero(e, var->type));
    /* Renew at each declaration, including on each trip through a loop.
     * Methods on an unchanged automatic value share its snapshot. */
    if (var->bound_context && !var->reassigned) {
      var->context_slot = e->out->locals++;
      EMIT(e, LOCAL_NEW, var->context_slot, var->reg);
    }
    return;
  }
  if (linear_aggregate(var->type) && !var->type->count && var->type->kind == C_ARRAY) {
    linear_unsupported(e, var->init, "a variable-length array");
  }
  move(e, var->reg,
       var->slot >= 0 ? linear_variable(e, var) : linear_frame(e, var->type));
  if (!var->init) {
    return;
  }
  if (linear_aggregate(var->type)) {
    uint32_t zero = linear_word_const(e, 0);
    uint32_t size = linear_word_const(e, (uint32_t)c99_sizeof(e->m->c, var->type));
    linear_memory(e, ZX_MEMORY_FILL, var->reg, zero, size);
  }
  linear_init(e, var->reg, var->type, var->init);
  if (var->bound_context && !var->reassigned) {
    var->context_slot = e->out->locals++;
    EMIT(e, LOCAL_NEW, var->context_slot, linear_load(e, var->reg, var->type));
  }
}

static void linear_return(Emit *e, CExpr *expr) {
  CType *result = e->fn->type->base;
  uint32_t v;
  CObject fields;
  if (!e->inlined && splits_result(e, e->fn, &fields)) {
    v = expr ? load_result(e, linear_value(e, expr), &fields)
             : typed_const(e, field_type(fields.fields[0].load), 0);
  } else if (expr && result->kind != C_VOID) {
    if (result->kind == C_RECORD) {
      /* Every caller passes storage that only it knows. */
      v = e->inlined ? e->inlined->sret : e->sret_reg;
      linear_record(e, v, expr, result);
    } else {
      v = typed_cast(e, linear_value(e, expr), expr->type, result);
    }
  } else {
    if (expr) {
      linear_value(e, expr);
    }
    v = result->kind == C_VOID     ? undefined_value(e)
        : result->kind == C_RECORD ? (e->inlined ? e->inlined->sret : e->sret_reg)
                                   : linear_zero(e, result);
  }
  if (e->inlined) {
    if (result->kind != C_RECORD) {
      move(e, e->inlined->result, v);
    }
    words_push(&e->inlined->exits, jump(e));
    return;
  }
  normal_termination(e);
  /* Returning from main is a call to exit. Zero ends the program as usual. */
  if (program_entry(e) && result->kind == C_INT && expr &&
      !(expr->kind == CX_INT && !(expr->integer & 0xffffffff))) {
    uint32_t success = EMIT(e, BRANCH, v, 0);
    uint32_t terminate = TEMP(e, BUILTIN, ZX_BUILTIN_C_TERMINATE);
    TEMP(e, CALL, terminate, v, const32(e, 0));
    patch(e, success, 1, here(e));
  }
  if (e->fn->number_entry) {
    v = typed_cast(e, v, result, c99_int_type(C_DOUBLE));
  }
  EMIT(e, RETURN, v);
}

#include "frame_fields.h"

/* Whether OP reads the address of the static data, or may do so. */
static int reads_static(const Emit *e, const ZxInstruction *op) {
  for (uint32_t k = first_read(op->op); e->static_used && k < op->count; k++) {
    if (op->args[k] == e->static_reg && !program_number(op->op, k)) {
      return 1;
    }
  }
  return 0;
}

/* Reads the static base through the register WIDE. */
static void linear_static_base(Emit *e, uint32_t wide) {
  EMIT(e, GLOBAL_GET, wide, (uint32_t)e->m->module->index, SLOT_STATIC_BLOCK);
  EMIT(e, TYPED_CONVERT, e->static_reg, 0, ZX01_I64, ZX01_I32, wide);
}

/* Enter the frame and read the static base, then leave the frame before every return.
   A few uses, often of messages for errors, each read the base themselves. Branch
   targets shift past the prologue. */
static void linear_prologue(Emit *e) {
  if (!e->static_used && !e->frame_bytes) {
    return;
  }
  ZxFunction *out = e->out;
  ZxInstruction *body = out->code;
  uint32_t length = out->length;
  uint32_t *lines = out->code_lines;
  out->code = NULL;
  out->code_lines = NULL;
  out->length = 0;
  e->code = (CodeBuffer){0};
  e->registers = e->peak;
  uint32_t uses = 0;
  for (uint32_t i = 0; i < length; i++) {
    uses += (uint32_t)reads_static(e, &body[i]);
  }
  int apart = uses <= 3;
  uint32_t wide = e->static_used ? fresh(e) : 0;
  if (e->static_used && !apart) {
    linear_static_base(e, wide);
  }
  C99 *unit = e->m->alt_unit;
  CFn *stack = unit && e->fn != unit->alt_frame ? unit->alt_frame : NULL;
  uint32_t size = 0, left = 0, alt = 0, active = 0, reserved = 0, zero = 0;
  if (e->frame_bytes) {
    size = linear_word_const(e, (uint32_t)((e->frame_bytes + 15) & ~(size_t)15));
    /* Only an image using sigaltstack needs the alternate frame allocator.
       A handler consumes no space on the ordinary shadow stack. */
    if (stack) {
      if (unit != e->m->c) {
        linear_unit_base(e, unit);
      }
      zero = linear_word_const(e, 0);
      alt = TEMP(e, DIRECT, stack->typed_index, size, zero);
      active = typed_compare(e, ZX01_I32, 1, alt, zero);
      reserved = TEMP(e, TYPED_SELECT, active, size, zero);
      size = TEMP(e, TYPED_SELECT, active, zero, size);
    }
    EMIT(e, TYPED_MEMORY, e->frame_reg, ZX_MEMORY_ENTER, size, size, size);
    if (stack) {
      EMIT(e, TYPED_SELECT, e->frame_reg, active, alt, e->frame_reg);
    }
    left = fresh(e);
  }
  uint32_t *map = resize_array(NULL, (size_t)length + 1, sizeof *map);
  uint32_t at = here(e);
  for (uint32_t i = 0; i < length; i++) {
    map[i] = at;
    at += body[i].op == ZX_OP_RETURN && size ? (stack ? 3 : 2) : 1;
    at += apart && reads_static(e, &body[i]) ? 2 : 0;
  }
  map[length] = at;
  for (SourceInitializer *span = e->module->initializers; span; span = span->next) {
    if (span->function == e->index) {
      span->first = map[span->first];
      span->end = map[span->end];
    }
  }
  for (uint32_t i = 0; i < length; i++) {
    ZxInstruction *op = &body[i];
    e->code.line = lines ? lines[i] : 0;
    if (apart && reads_static(e, op)) {
      linear_static_base(e, wide);
    }
    if (op->op == ZX_OP_RETURN && size) {
      if (stack) {
        EMIT(e, DIRECT, left, stack->typed_index, zero, reserved);
      }
      EMIT(e, TYPED_MEMORY, left, ZX_MEMORY_LEAVE, size, size, size);
    }
    if (op->op == ZX_OP_JUMP) {
      EMIT(e, JUMP, map[op->args[0]]);
    } else if (op->op == ZX_OP_BRANCH) {
      EMIT(e, BRANCH, op->args[0], map[op->args[1]]);
    } else {
      emit_words(e, op->op, op->args, op->count);
    }
  }
  free(map);
  free(body);
  free(lines);
}

static void linear_emitter(Emit *e, CModule *m, CFn *fn, uint32_t index) {
  *e = (Emit){0};
  e->frontend = m->frontend;
  e->module = m->module;
  e->m = m;
  e->fn = fn;
  e->index = index;
  e->out = &m->program->functions[index];
}

static unsigned char linear_tag(Emit *e, CType *t) {
  if (t->kind == C_VOID) {
    return ZX01_TYPED_TAG | ZX01_VOID;
  }
  uint32_t kind = linear_kind(e, t);
  return kind == ZX01_DYN ? 255 : (unsigned char)(ZX01_TYPED_TAG | kind);
}

static size_t linear_arity(Emit *e, CFn *fn) {
  CObject fields;
  size_t count = fn->type->base->kind == C_RECORD && !splits_result(e, fn, &fields);
  int split = splits_records(e, fn);
  for (CVar *v = fn->params; v; v = v->next) {
    count += split && split_record(e, v->type, &fields) ? fields.count : 1;
  }
  return count;
}

/* The typed body: an aggregate result goes to the caller's address, passed
   first, and variadic arguments arrive as the address of their buffer. */
static void emit_linear_body(CModule *m, CFn *fn) {
  Emit e;
  linear_emitter(&e, m, fn, fn->typed_index);
  ZxFunction *out = e.out;
  CType *result = fn->type->base;
  *out = (ZxFunction){.name = frontend_name(m->frontend, fn->name),
                      .module = (uint32_t)m->module->index,
                      .source_line = (uint32_t)fn->line,
                      .result = fn->number_entry ? ZX01_TYPED_TAG | ZX01_F64
                                                 : linear_tag(&e, result)};
  e.static_reg = fresh(&e);
  e.frame_reg = fresh(&e);
  size_t arity = linear_arity(&e, fn);
  if (fn->reads_arguments && !shared_value_entry(fn)) {
    c99_error(m->c, fn->line, fn->file,
              "a function using zxv_arguments must take and return zx_value");
  }
  /* A function that reads its whole argument list has no fixed arity. Its
     parameters are the first arguments, and undefined past the last one. */
  out->arity = out->locals = fn->reads_arguments ? 0 : (uint32_t)arity;
  out->parameters = resize_array(NULL, arity ? arity : 1, 1);
  if (fn->reads_arguments) {
    out->result = ZX_RESULT_PACK;
  }
  uint32_t position = 0;
  CObject returned;
  if (splits_result(&e, fn, &returned)) {
    out->result = (unsigned char)(ZX01_TYPED_TAG | field_type(returned.fields[0].load));
  } else if (result->kind == C_RECORD) {
    out->parameters[position] = ZX01_TYPED_TAG | ZX01_I32;
    e.sret_reg = fresh(&e);
    move(&e, e.sret_reg, TEMP(&e, LOCAL_GET, position++));
  }
  int split = splits_records(&e, fn);
  for (CVar *v = fn->params; v; v = v->next, position++) {
    CObject fields;
    if (split && split_record(&e, v->type, &fields)) {
      v->reg = fresh(&e);
      move(&e, v->reg, linear_frame(&e, v->type));
      for (uint32_t i = 0; i < fields.count; i++) {
        const CField *field = &fields.fields[i];
        out->parameters[position] =
            (unsigned char)(ZX01_TYPED_TAG | field_type(field->load));
        uint32_t at = linear_offset(&e, v->reg, field->offset);
        EMIT(&e, TYPED_STORE, field_store(field->load), at,
             TEMP(&e, LOCAL_GET, position));
        position++;
      }
      position--;
      continue;
    }
    out->parameters[position] =
        fn->number_entry ? ZX01_TYPED_TAG | ZX01_F64 : linear_tag(&e, v->type);
    uint32_t incoming = fn->reads_arguments ? TEMP(&e, ARGUMENT, position)
                                            : TEMP(&e, LOCAL_GET, position);
    if (fn->number_entry) {
      v->reg = typed_cast(&e, incoming, c99_int_type(C_DOUBLE), v->type);
      continue;
    }
    v->reg = fresh(&e);
    if (v->type->kind == C_RECORD && !fn->reads_arguments) {
      frame_object(&e, v->type, 0, position + 1);
    }
    if (v->type->kind != C_RECORD && variable_memory(v)) {
      move(&e, v->reg, linear_frame(&e, v->type));
      linear_store(&e, v->reg, incoming, v->type);
    } else {
      move(&e, v->reg, incoming);
    }
  }
  /* Intervening calls propagate a pending jump but never compare its owner.
   * Only an activation that saves a continuation needs a unique identity. */
  if (fn->saves_context) {
    uint32_t calls = TEMP(&e, GLOBAL_GET, m->shared_module, SLOT_JUMP_CALLS);
    e.frame = typed_op(&e, ZX01_I32, ZX01_ADD, calls, linear_word_const(&e, 1));
    EMIT(&e, GLOBAL_SET, m->shared_module, SLOT_JUMP_CALLS, e.frame);
  }
  e.reserved = e.registers;
  /* A lone return cannot fall through. Its expression still uses the normal
     exit, frame and nonlocal jump machinery, including source positions. */
  CStmt *only = fn->body->kind == CS_BLOCK ? fn->body->list : NULL;
  if (only && only->kind == CS_RETURN && !only->next) {
    if (m->own || e.frontend->module_lines) {
      e.code.line = (uint32_t)(only->line ? only->line : fn->body->line);
    }
    linear_return(&e, only->expr);
  } else {
    statement(&e, fn->body);
    linear_return(&e, NULL);
  }
  emit_unwind(&e);
  resolve_gotos(&e);
  keep_fields_in_registers(&e);
  linear_prologue(&e);
  words_free(&e.objects);
  words_free(&e.record_calls);
  free(e.object_types);
  out->registers = e.peak;
}

/* Whether a value of this type crosses to other languages as one Number. */
static int linear_plain_number(CType *t) {
  if (t->kind >= C_BOOL && t->kind <= C_DOUBLE) {
    return t->kind < C_LONG || t->kind > C_ULLONG;
  }
  return t->kind != C_VOID && !linear_dynamic(t) && !c99_is_nonreal(t) &&
         !c99_is_wide_integer(t);
}

/* Closures, exports and calls through function pointers enter here. Numbers
   have their declared type, so native code needs no frame for the entry. Other
   values are dynamic and convert to and from the typed body's ABI. */
static void emit_linear_entry(CModule *m, CFn *fn) {
  Emit e;
  linear_emitter(&e, m, fn, (uint32_t)fn->index);
  ZxFunction *out = e.out;
  CType *result = fn->type->base;
  *out =
      (ZxFunction){.name = frontend_name(m->frontend, fn->name),
                   .module = (uint32_t)m->module->index,
                   .source_line = (uint32_t)fn->line,
                   .result = result->kind == C_VOID ? ZX01_TYPED_TAG | ZX01_VOID
                             : result->kind == C_RECORD || linear_plain_number(result)
                                 ? ZX01_TYPED_TAG | ZX01_F64
                                 : 255};
  CType *real = c99_int_type(C_DOUBLE);
  size_t arity = result->kind == C_RECORD, count = linear_arity(&e, fn) + 1;
  for (CVar *v = fn->params; v; v = v->next) {
    arity++;
  }
  out->arity = out->locals = (uint32_t)arity;
  out->parameters = resize_array(NULL, arity ? arity : 1, 1);
  uint32_t local[24];
  uint32_t *words = count <= sizeof local / sizeof *local
                        ? local
                        : resize_array(NULL, count, sizeof *words);
  words[0] = fn->typed_index;
  uint32_t position = 0, destination = 0;
  CObject returned;
  int fields_returned = splits_result(&e, fn, &returned),
      split = splits_records(&e, fn);
  count = 1;
  if (result->kind == C_RECORD) {
    out->parameters[position] = ZX01_TYPED_TAG | ZX01_F64;
    uint32_t incoming = TEMP(&e, LOCAL_GET, position++);
    destination = typed_cast(&e, incoming, real, linear_word());
    if (!fields_returned) {
      words[count++] = destination;
    }
  }
  for (CVar *v = fn->params; v; v = v->next, position++) {
    int plain = linear_plain_number(v->type);
    out->parameters[position] = plain                     ? ZX01_TYPED_TAG | ZX01_F64
                                : linear_dynamic(v->type) ? 255
                                : c99_is_wide_integer(v->type) ? ZX_OBJECT
                                                               : ZX_NUMBER;
    uint32_t incoming = TEMP(&e, LOCAL_GET, position);
    CType *target = linear_address_type(v->type) ? linear_word() : v->type;
    words[count] = plain ? typed_cast(&e, incoming, real, target)
                         : linear_abi_unbox(&e, incoming, v->type);
    CObject fields;
    count += split && split_record(&e, v->type, &fields)
                 ? field_values(&e, words[count], &fields, words + count)
                 : 1;
  }
  uint32_t value = temporary(&e, ZX_OP_DIRECT, words, count);
  if (fields_returned) {
    store_result(&e, destination, &returned, value);
    value = destination;
  }
  if (words != local) {
    free(words);
  }
  value = result->kind == C_VOID     ? undefined_value(&e)
          : result->kind == C_RECORD ? linear_box(&e, value, linear_word())
                                     : linear_abi_box(&e, value, result);
  EMIT(&e, RETURN, value);
  out->registers = e.peak;
}

/* The unit's static base, running its initializer first when needed. */
static void emit_linear_static(CModule *m, CFn *base, uint32_t index, uint32_t init) {
  Emit e;
  linear_emitter(&e, m, base, index);
  ZxFunction *out = e.out;
  *out = (ZxFunction){.name = frontend_name(m->frontend, "__c_static"),
                      .module = (uint32_t)m->module->index,
                      .source_line = 1,
                      .result = ZX01_TYPED_TAG | ZX01_I32};
  out->parameters = resize_array(NULL, 1, 1);
  out->parameters[0] = ZX_VOID;
  uint32_t wide = fresh(&e), value = fresh(&e);
  e.static_reg = value;
  linear_static_base(&e, wide);
  uint32_t missing = typed_compare(&e, ZX01_I32, 0, value, linear_word_const(&e, 0));
  uint32_t ready = EMIT(&e, BRANCH, missing, 0);
  TEMP(&e, CALL, TEMP(&e, CLOSURE, init));
  linear_static_base(&e, wide);
  patch(&e, ready, 1, here(&e));
  EMIT(&e, RETURN, value);
  out->registers = e.peak;
}

/* Constant data must exist before a deferred initializer can call C code.
 * Object reads and calls are deferred; addresses and function names are data. */
static int static_address(CExpr *x) {
  switch (x->kind) {
  case CX_NAME:
  case CX_STRING:
    return 1;
  case CX_MEMBER:
    return static_data(x->a);
  case CX_INDEX:
    return static_data(x->a) && static_data(x->b);
  case CX_UNARY:
    return x->op == '*' && static_data(x->a);
  default:
    return 0;
  }
}

static int static_data(CExpr *x) {
  if (!x) {
    return 1;
  }
  switch (x->kind) {
  case CX_INT:
  case CX_FLOAT:
  case CX_STRING:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return 1;
  case CX_NAME: {
    CVar *var = (CVar *)x->cast;
    return var->storage == 4 || var->type->kind == C_FUNCTION ||
           var->type->kind == C_ARRAY;
  }
  case CX_UNARY:
    return (x->op == '&' && static_address(x->a)) ||
           ((x->op == '+' || x->op == '-' || x->op == '~' || x->op == '!') &&
            static_data(x->a));
  case CX_POPCOUNT:
  case CX_CTZ:
  case CX_BSWAP:
  case CX_CAST:
    return static_data(x->a);
  case CX_BINARY:
  case CX_LOGICAL:
  case CX_COMMA:
    return static_data(x->a) && static_data(x->b);
  case CX_CONDITIONAL:
    return static_data(x->a) && static_data(x->b) && static_data(x->c);
  case CX_INITIALIZER:
    for (CExpr *item = x->args; item; item = item->next) {
      if (!static_data(item)) {
        return 0;
      }
    }
    return 1;
  case CX_DESIGNATED:
    return static_data(x->c);
  default:
    return 0;
  }
}

static int same_static_users(const CStatic *a, const CStatic *b) {
  return a->users.count == b->users.count &&
         (!a->users.count || !memcmp(a->users.data, b->users.data,
                                     a->users.count * sizeof *a->users.data));
}

/* Static initializer users are resolved after emission. Only combine
 * literals demanded by exactly the same set of initializers. */
static int same_owners(const CStaticRef *a, const CStaticRef *b) {
  while (a && b && a->entry == b->entry) {
    a = a->next;
    b = b->next;
  }
  return a == b;
}

static CStatic *emit_literal_run(Emit *e, CStatic *start) {
  CStatic *last = start;
  size_t size = start->length + start->unit;
  for (CStatic *s = start->next; s && !s->var && s->used; s = s->next) {
    if (!same_owners(s->owners, start->owners) || s->offset != start->offset + size ||
        size >= 65536 || s->length + s->unit > 65536 - size ||
        !same_static_users(start, s)) {
      break;
    }
    last = s;
    size += s->length + s->unit;
  }
  uint32_t first = here(e);
  uint32_t at = linear_offset(e, e->static_reg, start->offset);
  uint32_t data;
  if (start == last) {
    data = byte_string(e, start->text, start->length, start->unit);
  } else {
    char *bytes = calloc(size, 1);
    if (!bytes) {
      zx_error("out of memory");
    }
    for (CStatic *s = start; s != last->next; s = s->next) {
      memcpy(bytes + (s->offset - start->offset), s->text, s->length);
    }
    data = byte_string(e, bytes, size, 0);
    free(bytes);
  }
  linear_memory(e, ZX_MEMORY_DATA, at, data, at);
  clear_above(e, e->reserved);
  for (CStatic *s = start; s != last->next; s = s->next) {
    s->first = first;
    s->end = here(e);
  }
  return last;
}

/* Publish closures, allocate zeroed storage, fill data, then run deferred
 * initializers in declaration order before the explicit module initializer. */
static void emit_linear_init(CModule *m, CFn *init, uint32_t index) {
  C99 *c = m->c;
  uint32_t regexp = frontend_regexp_installer(m->frontend, m->module);
  Emit e;
  linear_emitter(&e, m, init, index);
  ZxFunction *out = e.out;
  *out = (ZxFunction){.name = frontend_name(m->frontend, "__c_init"),
                      .module = (uint32_t)m->module->index,
                      .source_line = 1,
                      .result = 255};
  out->parameters = resize_array(NULL, 1, 1);
  out->parameters[0] = ZX_VOID;
  uint32_t module = (uint32_t)m->module->index;
  uint32_t current = linear_slot_get(&e, SLOT_STATIC_BLOCK, ZX01_I32);
  uint32_t missing = typed_compare(&e, ZX01_I32, 0, current, linear_word_const(&e, 0));
  uint32_t ready = EMIT(&e, BRANCH, missing, 0);
  /* Each store publishes its closure before the next definition. Use one
   * temporary for the whole run so the register and flow tables stay small. */
  uint32_t closure = fresh(&e);
  static const int helpers[] = {HELPER_VALUE_BIND, HELPER_VALUE_PARTIAL,
                                HELPER_BIND_METHOD};
  for (size_t i = 0; i < sizeof helpers / sizeof *helpers; i++) {
    if (c->helper_mask & (1u << helpers[i])) {
      uint32_t offset = helper_offset(c, helpers[i]);
      EMIT(&e, CLOSURE, closure, c->function_base + offset);
      EMIT(&e, GLOBAL_SET, module, SLOT_HELPERS + offset, closure);
    }
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && fn->needs_closure) {
      EMIT(&e, CLOSURE, closure, (uint32_t)fn->index);
      EMIT(&e, GLOBAL_SET, module, (uint32_t)fn->slot, closure);
    }
  }
  e.registers = closure;
  uint32_t one = linear_word_const(&e, 1);
  uint32_t bytes = linear_word_const(&e, (uint32_t)m->static_bytes);
  e.static_reg = fresh(&e);
  EMIT(&e, TYPED_MEMORY, e.static_reg, ZX_MEMORY_ZEROED, one, bytes, one);
  linear_slot_set(&e, SLOT_STATIC_BLOCK, ZX01_I32, e.static_reg);
  e.reserved = e.registers;
  /* Promoted objects have the same C zero value as objects in linear memory,
   * including when a deferred initializer observes a later declaration. */
  for (CStatic *s = m->statics; s; s = s->next) {
    if (s->var && s->var->pointer_slot) {
      linear_slot_set(&e, s->var->pointer_slot, linear_kind(&e, s->var->type),
                      linear_zero(&e, s->var->type));
      clear_above(&e, e.reserved);
    }
    /* A literal passed straight to a ZX value is a ZX string; only literals
     * whose address some code takes need their bytes in linear memory. */
    if (!s->var && s->used) {
      s = emit_literal_run(&e, s);
    }
  }

  if (regexp != UINT32_MAX) {
    TEMP(&e, CALL, TEMP(&e, CLOSURE, regexp));
    clear_above(&e, e.reserved);
  }
  if (m->module->javascript_json) {
    SourceModule *library = m->module->javascript_json;
    Symbol *install = frontend_find(library->scope, "installJSON", 0);
    if (!install) {
      c99_error(c, 1, m->module->path, "JSON compatibility installer is not linked");
    }
    uint32_t function = TEMP(&e, GLOBAL_GET, library->index, install->slot);
    TEMP(&e, CALL, function);
    clear_above(&e, e.reserved);
  }
  for (int deferred = 0; deferred < 2; deferred++) {
    for (CStatic *s = m->statics; s; s = s->next) {
      if (!s->var || !s->init || static_data(s->init) == deferred) {
        continue;
      }
      if (s->var->pointer_slot) {
        CExpr *init = s->init;
        while (init && init->kind == CX_INITIALIZER && init->args) {
          init = init->args;
        }
        uint32_t value =
            init ? typed_cast(&e, linear_value(&e, init), init->type, s->var->type)
                 : linear_zero(&e, s->var->type);
        linear_slot_set(&e, s->var->pointer_slot, linear_kind(&e, s->var->type), value);
        clear_above(&e, e.reserved);
        continue;
      }
      uint32_t first = here(&e);
      uint32_t at = linear_offset(&e, e.static_reg, s->offset);
      int removable = !deferred && s->var->storage == 1 &&
                      s->var->type->kind == C_ARRAY &&
                      (s->var->type->base->qualifiers & C_QUAL_CONST);
      e.initializing_table = removable ? s : NULL;
      if (!linear_table(&e, at, s->var->type, s->init)) {
        linear_init(&e, at, s->var->type, s->init);
      }
      clear_above(&e, e.reserved);
      e.initializing_table = NULL;
      if (removable) {
        s->first = first;
        s->end = here(&e);
      }
    }
  }
  /* A pointer table and the strings it references are needed by the same
   * functions. Wait for later initializers that can also take its address.
   * Other static uses record the module initializer itself as a user. */
  for (CStatic *s = m->statics; s; s = s->next) {
    for (CStaticRef *use = s->literals; use; use = use->next) {
      for (size_t i = 0; i < s->users.count; i++) {
        static_user(use->entry, s->users.data[i]);
      }
    }
  }
  /* By now even references from later static initializers are known. The
   * linker keeps the whole span if any function taking the address survives. */
  for (CStatic *s = m->statics; s; s = s->next) {
    if (s->first < s->end) {
      /* A run often has thousands of identical demands after table propagation. */
      if (s->next && s->first == s->next->first && s->end == s->next->end &&
          same_static_users(s, s->next)) {
        continue;
      }
      for (size_t i = 0; i < s->users.count; i++) {
        SourceInitializer *span = source_alloc(&m->frontend->arena, sizeof *span);
        *span = (SourceInitializer){.function = index,
                                    .first = s->first,
                                    .end = s->end,
                                    .slot = UINT32_MAX,
                                    .next = m->module->initializers,
                                    .demanded_function = s->users.data[i]};
        m->module->initializers = span;
      }
    }
  }
  if (c->initializer) {
    TEMP(&e, DIRECT, c->initializer->typed_index);
  }
  /* C of another package reaches this data through __c_static. Every image keeps
   * that function, whether or not it holds such a caller. */
  if (m->static_bytes && frontend_shared_file(c->frontend, module)) {
    TEMP(&e, DIRECT, index + 1);
  }
  patch(&e, ready, 1, here(&e));
  EMIT(&e, RETURN, undefined_value(&e));
  out->registers = e.peak;
}

/* A C value as a dynamic operand for ZX value operations. */
static uint32_t expression(Emit *e, CExpr *expr) {
  return linear_box(e, linear_value(e, expr), expr->type);
}

/* ---------- statements ---------- */

static void clear_above(Emit *e, uint32_t watermark) {
  if (e->registers > watermark) {
    EMIT(e, CLEAR, watermark, e->registers - watermark);
    e->scratch_start = here(e);
    e->registers = watermark;
  }
}

/* Drops temporaries above the reserved watermark after a statement. */
static void clear_temps(Emit *e) {
  clear_above(e, e->reserved);
}

static void declare_variable(Emit *e, CVar *var) {
  if (var->storage == 3) {
    return; /* typedef: no runtime object */
  }
  if (var->storage == 1 || var->storage == 2) {
    return; /* static storage initializes in the module init function */
  }
  linear_declare(e, var);
}

static uint64_t switch_case_bits(CLoopCtx *ctx, uint64_t value) {
  return c99_is_wide_integer(ctx->switch_type) ? value : (uint32_t)value;
}

/* Collects case labels for the innermost switch, stopping at nested
 * switches. Duplicate values fail the same way C requires. */
static void collect_cases(Emit *e, CStmt *stmt, CLoopCtx *ctx) {
  if (!stmt) {
    return;
  }
  switch (stmt->kind) {
  case CS_CASE: {
    uint64_t bits = switch_case_bits(ctx, stmt->case_value);
    if (ctx->case_count == ctx->case_capacity) {
      ctx->case_capacity = ctx->case_capacity ? ctx->case_capacity * 2 : 8;
      ctx->cases = resize_array(ctx->cases, ctx->case_capacity, sizeof *ctx->cases);
    }
    size_t index = ctx->case_count++;
    ctx->cases[index] = (CCase){bits, stmt, index, 0, 0};
    collect_cases(e, stmt->body, ctx);
    return;
  }
  case CS_DEFAULT:
    if (ctx->has_default) {
      c99_error(e->m->c, stmt->line, stmt->file, "multiple default labels");
    }
    ctx->has_default = 1;
    collect_cases(e, stmt->body, ctx);
    return;
  case CS_SWITCH:
    return; /* nested switches own their labels */
  case CS_BLOCK:
    for (CStmt *n = stmt->list; n; n = n->next) {
      collect_cases(e, n, ctx);
    }
    return;
  case CS_IF:
    collect_cases(e, stmt->body, ctx);
    collect_cases(e, stmt->else_body, ctx);
    return;
  case CS_WHILE:
  case CS_DO:
  case CS_FOR:
    collect_cases(e, stmt->body, ctx);
    return;
  case CS_LABEL:
    collect_cases(e, stmt->body, ctx);
    return;
  default:
    return;
  }
}

static int compare_cases(const void *left, const void *right) {
  const CCase *a = left, *b = right;
  if (a->bits != b->bits) {
    return a->bits < b->bits ? -1 : 1;
  }
  return (a->order > b->order) - (a->order < b->order);
}

static void order_cases(Emit *e, CLoopCtx *ctx) {
  for (size_t i = 1; i < ctx->case_count; i++) {
    if (ctx->cases[i - 1].bits > ctx->cases[i].bits) {
      qsort(ctx->cases, ctx->case_count, sizeof *ctx->cases, compare_cases);
      break;
    }
  }
  for (size_t i = 1; i < ctx->case_count; i++) {
    if (ctx->cases[i - 1].bits == ctx->cases[i].bits) {
      CStmt *label = ctx->cases[i].label;
      c99_error(e->m->c, label->line, label->file, "duplicate case value 0x%llx",
                (unsigned long long)label->case_value);
    }
  }
  /* Consecutive labels in the same statement list have one destination.
   * Compact only after checking duplicates and before partitioning the tree. */
  size_t used = 0;
  for (size_t i = 0; i < ctx->case_count;) {
    size_t first = i++;
    while (
        i < ctx->case_count && ctx->cases[i - 1].label->next == ctx->cases[i].label &&
        ctx->cases[i].bits - ctx->cases[i - 1].bits == 1 && i - first <= UINT32_MAX) {
      i++;
    }
    if (used != first) {
      ctx->cases[used] = ctx->cases[first];
    }
    ctx->cases[used++].span = (uint32_t)(i - first - 1);
  }
  ctx->case_count = used;
}

/* Partition by unsigned representation even for signed switches. Only equality
 * is observable. Each branch consumes its two temporaries before either edge. */
static void switch_dispatch(Emit *e, uint32_t kind, uint32_t value, CCase *cases,
                            size_t count, CWords *misses) {
  uint32_t mark = e->registers;
  while (count > 6) {
    size_t mid = count / 2;
    uint32_t pivot = typed_const(e, kind, cases[mid].bits);
    uint32_t lower = typed_compare(e, kind, 6, value, pivot);
    uint32_t upper = EMIT(e, BRANCH, lower, 0);
    e->registers = mark;
    switch_dispatch(e, kind, value, cases, mid, misses);
    patch(e, upper, 1, here(e));
    cases += mid;
    count -= mid;
  }
  for (size_t i = 0; i < count; i++) {
    uint32_t different;
    if (cases[i].span) {
      /* Unsigned subtraction also rejects values below the lower bound. */
      uint32_t offset = value;
      if (cases[i].bits) {
        uint32_t low = typed_const(e, kind, cases[i].bits);
        offset = typed_op(e, kind, ZX01_SUB, value, low);
      }
      different =
          typed_compare(e, kind, 8, offset, typed_const(e, kind, cases[i].span));
    } else {
      uint32_t label = typed_const(e, kind, cases[i].bits);
      different = typed_compare(e, kind, 1, value, label);
    }
    cases[i].branch = EMIT(e, BRANCH, different, 0);
    e->registers = mark;
  }
  words_push(misses, jump(e));
}

static int program_entry(Emit *e) {
  return e->module == e->frontend->entry && !strcmp(e->fn->name, "main");
}

static void normal_termination(Emit *e) {
  if (e->m->exit_handlers && program_entry(e)) {
    uint32_t callback = TEMP(e, CLOSURE, (uint32_t)e->m->exit_handlers->index);
    TEMP(e, CALL, callback);
  }
}

/* A scalar scratch register holds no heap reference to release at the end
 * of an expression. Keep short runs in one block, with a periodic boundary
 * to bound the number of decoded registers for long generated functions.
 * A move to a reserved local survives the ordinary clear as well. */
static int scalar_scratch(Emit *e, uint32_t start) {
  if (here(e) - e->scratch_start >= 128) {
    return 0;
  }
  for (uint32_t i = start; i < here(e); i++) {
    const ZxInstruction *op = &e->out->code[i];
    switch (op->op) {
    case ZX_OP_TYPED_CONST:
    case ZX_OP_TYPED:
    case ZX_OP_TYPED_COMPARE:
    case ZX_OP_TYPED_CONVERT:
      break;
    case ZX_OP_DIRECT:
      if (i + 1 != e->scalar_call) {
        return 0;
      }
      break;
    case ZX_OP_MOVE:
      if (op->args[0] >= e->reserved) {
        return 0;
      }
      break;
    default:
      return 0;
    }
  }
  return 1;
}

static void statement(Emit *e, CStmt *stmt) {
  if (stmt && stmt->line && (e->m->own || e->frontend->module_lines)) {
    e->code.line = (uint32_t)stmt->line;
  }
  switch (stmt ? stmt->kind : CS_EMPTY) {
  case CS_BLOCK: {
    uint32_t reserved = e->reserved;
    for (CStmt *n = stmt->list; n; n = n->next) {
      statement(e, n);
    }
    if (e->registers > e->reserved) {
      EMIT(e, CLEAR, e->reserved, e->registers - e->reserved);
    }
    e->registers = e->reserved;
    e->reserved = reserved;
    break;
  }
  case CS_DECL: {
    for (CStmt *n = stmt->list; n; n = n->next) {
      CVar *var = (CVar *)n->expr;
      if (var) {
        declare_variable(e, var);
      }
    }
    e->reserved = e->registers;
    break;
  }
  case CS_EXPR:
    if (stmt->expr) {
      uint32_t start = here(e), mark = e->registers;
      typed_value(e, stmt->expr);
      if (mark == e->reserved && e->registers > mark && scalar_scratch(e, start)) {
        if (e->number_call > start && here(e) == e->number_call + 2 && stmt->next &&
            stmt->next->kind == CS_EXPR) {
          e->forward_at = here(e);
        }
        e->registers = mark;
        return;
      }
    }
    e->forward_at = 0;
    break;
  case CS_IF: {
    CWords exits = {0};
    branch_unless(e, stmt->expr, &exits);
    statement(e, stmt->body);
    if (stmt->else_body) {
      uint32_t done = jump(e);
      patch_exits(e, &exits, here(e));
      statement(e, stmt->else_body);
      patch(e, done, 0, here(e));
    } else {
      patch_exits(e, &exits, here(e));
    }
    break;
  }
  case CS_WHILE: {
    uint32_t top = here(e);
    CWords exits = {0};
    branch_unless(e, stmt->expr, &exits);
    CLoopCtx ctx = {0};
    ctx.parent = e->loops;
    e->loops = &ctx;
    statement(e, stmt->body);
    EMIT(e, JUMP, top);
    patch_exits(e, &exits, here(e));
    for (size_t i = 0; i < ctx.breaks.count; i++) {
      patch(e, ctx.breaks.data[i], 0, here(e));
    }
    for (size_t i = 0; i < ctx.continues.count; i++) {
      patch(e, ctx.continues.data[i], 0, top);
    }
    words_free(&ctx.breaks);
    words_free(&ctx.continues);
    e->loops = ctx.parent;
    break;
  }
  case CS_DO: {
    uint32_t top = here(e);
    CLoopCtx ctx = {0};
    ctx.parent = e->loops;
    e->loops = &ctx;
    statement(e, stmt->body);
    uint32_t condition_at = here(e);
    CWords exits = {0};
    branch_unless(e, stmt->expr, &exits);
    EMIT(e, JUMP, top);
    patch_exits(e, &exits, here(e));
    for (size_t i = 0; i < ctx.breaks.count; i++) {
      patch(e, ctx.breaks.data[i], 0, here(e));
    }
    for (size_t i = 0; i < ctx.continues.count; i++) {
      patch(e, ctx.continues.data[i], 0, condition_at);
    }
    words_free(&ctx.breaks);
    words_free(&ctx.continues);
    e->loops = ctx.parent;
    break;
  }
  case CS_FOR: {
    if (stmt->list) {
      statement(e, stmt->list);
    }
    uint32_t top = here(e);
    CWords exits = {0};
    if (stmt->expr) {
      branch_unless(e, stmt->expr, &exits);
    }
    CLoopCtx ctx = {0};
    ctx.parent = e->loops;
    e->loops = &ctx;
    statement(e, stmt->body);
    uint32_t step = here(e);
    if (stmt->else_body && stmt->else_body->expr) {
      typed_value(e, stmt->else_body->expr);
    }
    EMIT(e, JUMP, top);
    patch_exits(e, &exits, here(e));
    for (size_t i = 0; i < ctx.breaks.count; i++) {
      patch(e, ctx.breaks.data[i], 0, here(e));
    }
    for (size_t i = 0; i < ctx.continues.count; i++) {
      patch(e, ctx.continues.data[i], 0, step);
    }
    words_free(&ctx.breaks);
    words_free(&ctx.continues);
    e->loops = ctx.parent;
    break;
  }
  case CS_SWITCH: {
    uint32_t value = typed_value(e, stmt->expr);
    CLoopCtx ctx = {0};
    ctx.parent = e->loops;
    ctx.is_switch = 1;
    ctx.switch_type = stmt->expr->type;
    collect_cases(e, stmt->body, &ctx);
    e->loops = &ctx;
    CLoopCtx *previous_switch = e->switch_ctx;
    e->switch_ctx = &ctx;
    order_cases(e, &ctx);
    CWords misses = {0};
    switch_dispatch(e, typed_kind(ctx.switch_type), value, ctx.cases, ctx.case_count,
                    &misses);
    statement(e, stmt->body);
    uint32_t end = here(e);
    for (size_t i = 0; i < misses.count; i++) {
      patch(e, misses.data[i], 0, ctx.has_default ? ctx.default_position : end);
    }
    words_free(&misses);
    for (size_t i = 0; i < ctx.breaks.count; i++) {
      patch(e, ctx.breaks.data[i], 0, end);
    }
    free(ctx.cases);
    words_free(&ctx.breaks);
    words_free(&ctx.continues);
    e->loops = ctx.parent;
    e->switch_ctx = previous_switch;
    break;
  }
  case CS_CASE: {
    CLoopCtx *ctx = e->switch_ctx;
    if (!ctx) {
      c99_error(e->m->c, stmt->line, stmt->file, "case label not within a switch");
    }
    uint64_t bits = switch_case_bits(ctx, stmt->case_value);
    size_t lo = 0, hi = ctx->case_count;
    while (lo < hi) {
      size_t mid = lo + (hi - lo) / 2;
      const CCase *item = &ctx->cases[mid];
      if (bits >= item->bits && bits - item->bits <= item->span) {
        if (bits == item->bits) {
          patch(e, item->branch, 1, here(e));
        }
        return;
      }
      if (item->bits < bits) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    c99_error(e->m->c, stmt->line, stmt->file, "unregistered case value");
  }
  case CS_DEFAULT: {
    CLoopCtx *ctx = e->switch_ctx;
    if (!ctx) {
      c99_error(e->m->c, stmt->line, stmt->file, "default label not within a switch");
    }
    ctx->default_position = here(e);
    break;
  }
  case CS_BREAK: {
    CLoopCtx *ctx = e->loops;
    if (!ctx) {
      c99_error(e->m->c, stmt->line, stmt->file, "break outside a loop or switch");
    }
    words_push(&ctx->breaks, jump(e));
    break;
  }
  case CS_CONTINUE: {
    CLoopCtx *ctx = e->loops;
    while (ctx && ctx->is_switch) {
      ctx = ctx->parent;
    }
    if (!ctx) {
      c99_error(e->m->c, stmt->line, stmt->file, "continue outside a loop");
    }
    words_push(&ctx->continues, jump(e));
    break;
  }
  case CS_RETURN:
    linear_return(e, stmt->expr);
    break;
  case CS_GOTO: {
    CLabelNode *node = source_alloc(&e->frontend->arena, sizeof *node);
    *node = (CLabelNode){
        .name = stmt->text, .file = stmt->file, .line = stmt->line, .at = jump(e)};
    node->next = e->gotos;
    e->gotos = node;
    break;
  }
  case CS_LABEL: {
    for (CLabelNode *l = e->labels; l; l = l->next) {
      if (!strcmp(l->name, stmt->text)) {
        c99_error(e->m->c, stmt->line, stmt->file, "duplicate label '%s'", stmt->text);
      }
    }
    CLabelNode *node = source_alloc(&e->frontend->arena, sizeof *node);
    *node = (CLabelNode){.name = stmt->text, .at = here(e)};
    node->next = e->labels;
    e->labels = node;
    break;
  }
  case CS_EMPTY:
  default:
    break;
  }
  clear_temps(e);
}

/* ---------- function emission ---------- */

/* Unwind ordinary C calls by returning through their dispatchers. No native
 * stack address escapes, and only the activation that saved the jump resumes. */
static void emit_unwind(Emit *e) {
  if (e->unwind.count) {
    for (size_t i = 0; i < e->unwind.count; i++) {
      patch(e, e->unwind.data[i], 0, here(e));
    }
    e->registers = e->peak;
    if (e->continuations.count) {
      uint32_t module = e->m->shared_module;
      uint32_t frame = TEMP(e, GLOBAL_GET, module, SLOT_JUMP_FRAME);
      uint32_t elsewhere =
          EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 0, frame, e->frame_reg), 0);
      uint32_t call = TEMP(e, GLOBAL_GET, module, SLOT_JUMP_CALL);
      uint32_t outer =
          EMIT(e, BRANCH, typed_compare(e, ZX01_I32, 0, call, e->frame), 0);
      uint32_t site = TEMP(e, GLOBAL_GET, module, SLOT_JUMP_SITE);
      uint32_t value = TEMP(e, GLOBAL_GET, module, SLOT_JUMP_VALUE);
      set_jumping(e, module, 0);
      for (size_t i = 0; i < e->continuations.count; i += 2) {
        uint32_t here_too = typed_compare(e, ZX01_I32, 0, site,
                                          linear_word_const(e, (uint32_t)(i / 2)));
        uint32_t next = EMIT(e, BRANCH, here_too, 0);
        move(e, e->continuations.data[i + 1], value);
        EMIT(e, JUMP, e->continuations.data[i]);
        patch(e, next, 1, here(e));
      }
      patch(e, elsewhere, 1, here(e));
      patch(e, outer, 1, here(e));
    }
    if (!strcmp(e->fn->name, "main")) {
      EMIT(e, THROW, TEMP(e, STRING, name_index(e, "invalid longjmp target")));
    } else {
      CType *result = e->fn->type->base;
      CObject fields;
      EMIT(e, RETURN,
           splits_result(e, e->fn, &fields)
               ? typed_const(e, field_type(fields.fields[0].load), 0)
           : result->kind == C_VOID   ? undefined_value(e)
           : result->kind == C_RECORD ? e->sret_reg
                                      : linear_zero(e, result));
    }
  }
  words_free(&e->unwind);
  words_free(&e->continuations);
}

/* ---------- helper functions lowered as real ZX code ---------- */

static void helper_begin(Emit *h, CModule *m, uint32_t index, int helper, size_t arity,
                         const unsigned char *parameters) {
  linear_emitter(h, m, NULL, index);
  ZxFunction *out = h->out;
  *out = (ZxFunction){.name = frontend_name(m->frontend, helper_names[helper]),
                      .module = (uint32_t)m->module->index,
                      .result = 255,
                      .captures = 0};
  out->arity = (uint32_t)arity;
  out->locals = (uint32_t)arity;
  out->parameters = resize_array(NULL, arity ? arity : 1, 1);
  for (size_t i = 0; i < arity; i++) {
    out->parameters[i] = parameters[i];
  }
}

/* Whether A is at most B when their kinds differ. Both become numbers, which keeps
 * the order. An integer of any size can round to the other number: then the exact
 * integers decide, and an infinity lies beyond every integer. */
static void emit_order(Emit *e) {
  uint32_t a = TEMP(e, LOCAL_GET, 0), b = TEMP(e, LOCAL_GET, 1);
  uint32_t number = TEMP(e, BUILTIN, ZX_BUILTIN_NUMBER);
  uint32_t x = TEMP(e, CALL, number, a), y = TEMP(e, CALL, number, b);
  uint32_t same = EMIT(e, BRANCH, TEMP(e, ARITH, 7, x, y), 0);
  EMIT(e, RETURN, TEMP(e, ARITH, 9, x, y));
  patch(e, same, 1, here(e));
  uint32_t kind = TEMP(e, BUILTIN, ZX_BUILTIN_TYPE_NAME);
  uint32_t integer = TEMP(e, STRING, name_index(e, "bigint"));
  uint32_t first = TEMP(e, ARITH, 6, TEMP(e, CALL, kind, a), integer);
  uint32_t second = TEMP(e, ARITH, 6, TEMP(e, CALL, kind, b), integer);
  uint32_t mixed = EMIT(e, BRANCH, TEMP(e, ARITH, 6, first, second), 0);
  EMIT(e, RETURN, TEMP(e, BOOLEAN, 1));
  patch(e, mixed, 1, here(e));
  uint32_t zero = TEMP(e, ARITH, 1, x, x);
  uint32_t infinite = EMIT(e, BRANCH, TEMP(e, ARITH, 6, zero, zero), 0);
  uint32_t exact = TEMP(e, BUILTIN, ZX_BUILTIN_BIGINT);
  uint32_t left = TEMP(e, CALL, exact, a), right = TEMP(e, CALL, exact, b);
  EMIT(e, RETURN, TEMP(e, ARITH, 9, left, right));
  patch(e, infinite, 1, here(e));
  uint32_t positive = TEMP(e, ARITH, 10, x, TEMP(e, NUMBER, 0, 0));
  EMIT(e, RETURN, TEMP(e, ARITH, 6, first, positive));
}

static void emit_helper(CModule *m, int helper, uint32_t index, const CFn *target) {
  Emit h;
  switch (helper) {
  case HELPER_BIND_METHOD:
  case HELPER_VALUE_BIND:
  case HELPER_VALUE_PARTIAL: {
    static const unsigned char any_two[] = {255, 255};
    helper_begin(&h, m, index, helper, 2, any_two);
    uint32_t function = TEMP(&h, CELL_LOCAL, 0);
    uint32_t context = TEMP(&h, CELL_LOCAL, 1);
    uint32_t callback = TEMP(&h, CLOSURE, index + 1, function, context);
    EMIT(&h, RETURN, callback);
    break;
  }
  case HELPER_VALUE_FORWARD:
  case HELPER_METHOD:
  case HELPER_VALUE_CALLBACK: {
    helper_begin(&h, m, index, helper, 0, NULL);
    /* A statically known C callback needs only its context. */
    h.out->captures = target ? 1 : 2;
    uint32_t function = target ? target->typed_index : TEMP(&h, CAPTURE_GET, 0);
    uint32_t context = TEMP(&h, CAPTURE_GET, target ? 0 : 1);
    uint32_t arguments = TEMP(&h, VARARGS, 0);
    if (helper == HELPER_VALUE_FORWARD) {
      /* Pass the context as one argument, even when it is itself an array. */
      uint32_t single = TEMP(&h, BOOLEAN, 0);
      uint32_t spread = TEMP(&h, BOOLEAN, 1);
      EMIT(&h, RETURN,
           TEMP(&h, CALL_SPREAD, function, context, single, arguments, spread));
      break;
    }
    /* VARARGS carries Lua's multiple-return marker in the native runtime.
     * A C callback exposes an ordinary ZX array, including when returned. */
    uint32_t values = TEMP(&h, SPREAD_ARRAY, arguments, TEMP(&h, BOOLEAN, 1));
    uint32_t result = target ? TEMP(&h, DIRECT, function, context, values)
                             : TEMP(&h, CALL, function, context, values);
    EMIT(&h, RETURN, result);
    break;
  }
  case HELPER_ORDER: {
    static const unsigned char any_two[] = {255, 255};
    helper_begin(&h, m, index, helper, 2, any_two);
    emit_order(&h);
    break;
  }
  case HELPER_NUMBER: {
    static const unsigned char any[] = {255};
    helper_begin(&h, m, index, helper, 1, any);
    /* An integer of any size is no operand of plus: the runner says so. */
    uint32_t value = TEMP(&h, LOCAL_GET, 0);
    uint32_t kind = TEMP(&h, CALL, TEMP(&h, BUILTIN, ZX_BUILTIN_TYPE_NAME), value);
    uint32_t integer = TEMP(&h, STRING, name_index(&h, "bigint"));
    uint32_t other = EMIT(&h, BRANCH, TEMP(&h, ARITH, BIN_EQ, kind, integer), 0);
    EMIT(&h, RETURN, TEMP(&h, UNARY, UNARY_POS, value));
    patch(&h, other, 1, here(&h));
    EMIT(&h, RETURN, TEMP(&h, CALL, TEMP(&h, BUILTIN, ZX_BUILTIN_NUMBER), value));
    break;
  }
  default:
    return;
  }
  h.out->registers = h.registers;
}

/* strncmp takes (pointers, size_t number). */

/* ---------- aggregate initializers ---------- */

/* ---------- module driver ---------- */

/* Maps a C type onto the host Type captured in the image's descriptor table.
 * Arithmetic widens to number, complex crosses as its {real, imag} object and
 * 64-bit integers as {lo, hi}; pointer-to-function narrows to a ZX function,
 * and everything else crosses the dynamic boundary as a raw word the module's
 * own code produced, so the host contract stays opaque. */
Type *c99_host_type(Frontend *f, CType *t) {
  if (t->kind == C_VALUE) {
    /* A dynamic value crosses the boundary with no static contract,
       like a Lua export: the checker reads it as any. */
    return frontend_primitive(f, TYPE_ANY);
  }
  if (c99_is_nonreal(t)) {
    Type *host = frontend_primitive(f, ZX_OBJECT);
    Symbol *real = source_alloc(&f->arena, sizeof *real);
    Symbol *imag = source_alloc(&f->arena, sizeof *imag);
    *real = (Symbol){
        .name = "real", .type = frontend_primitive(f, ZX_NUMBER), .next = imag};
    *imag = (Symbol){.name = "imag", .type = frontend_primitive(f, ZX_NUMBER)};
    host->properties = real;
    return host;
  }
  if (c99_is_wide_integer(t)) {
    Type *host = frontend_primitive(f, ZX_OBJECT);
    Symbol *lo = source_alloc(&f->arena, sizeof *lo);
    Symbol *hi = source_alloc(&f->arena, sizeof *hi);
    *lo = (Symbol){.name = "lo", .type = frontend_primitive(f, ZX_NUMBER), .next = hi};
    *hi = (Symbol){.name = "hi", .type = frontend_primitive(f, ZX_NUMBER)};
    host->properties = lo;
    return host;
  }
  if (c99_is_arithmetic(t) || t->kind == C_ENUM) {
    return frontend_primitive(f, ZX_NUMBER);
  }
  if (t->kind == C_BOOL) {
    return frontend_primitive(f, ZX_BOOLEAN);
  }
  if (t->kind == C_POINTER && t->base->kind == C_FUNCTION) {
    return c99_host_type(f, t->base);
  }
  if (t->kind == C_FUNCTION) {
    CType *fn = t;
    Type *host = frontend_primitive(f, ZX_FUNCTION);
    host->arity = fn->param_count;
    host->required = fn->param_count;
    host->parameters = source_alloc(&f->arena, (fn->param_count ? fn->param_count : 1) *
                                                   sizeof *host->parameters);
    for (size_t i = 0; i < fn->param_count; i++) {
      host->parameters[i] = c99_host_type(f, fn->params[i]);
    }
    host->result = fn->base->kind == C_VOID ? frontend_primitive(f, TYPE_UNKNOWN)
                                            : c99_host_type(f, fn->base);
    return host;
  }
  return frontend_primitive(f, TYPE_UNKNOWN);
}

/* Builds a synthetic CFn for the module initializer so expression() and
 * statement() work on it without touching a user function. */
typedef struct {
  CFn base;
  CVar param_storage;
} InitFn;

/* A positional zx_value signature already has the closure ABI. Direct calls,
 * callbacks and exports can share one body without conversion or repacking. */
static int shared_value_entry(const CFn *fn) {
  if (fn->type->variadic || fn->type->base->kind != C_VALUE) {
    return 0;
  }
  for (const CVar *v = fn->params; v; v = v->next) {
    if (v->type->kind != C_VALUE) {
      return 0;
    }
  }
  return 1;
}

/* A small public word transform can do the entry conversions in its own
 * frame. The public signature remains (number) -> number, including the
 * truncation and range checks on incoming numbers. Direct C calls can
 * transfer a word exactly through double. Keep separate typed bodies when
 * multiple call sites would each need another pair of conversions. */
static int number_entry(const CFn *fn) {
  if (fn->is_static || !fn->needs_closure || fn->direct_sites > 1 ||
      fn->type->variadic || fn->type->param_count != 1 || !fn->params ||
      fn->params->next || variable_memory(fn->params) ||
      (fn->params->type->qualifiers & C_QUAL_VOLATILE) ||
      (fn->params->type->kind != C_INT && fn->params->type->kind != C_UINT) ||
      (fn->type->base->kind != C_INT && fn->type->base->kind != C_UINT) ||
      fn->body->kind != CS_BLOCK || !strcmp(fn->name, "main")) {
    return 0;
  }
  CStmt *body = fn->body->list;
  int budget = 24;
  return body && !body->next && body->kind == CS_RETURN &&
         leaf_expression(body->expr, &budget, 0);
}

/* Only bodies requiring an entry adapter need an additional function slot. */
static uint32_t typed_functions(C99 *c, uint32_t first) {
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    fn->typed = fn->defined && fn->body != NULL;
  }
  uint32_t count = 0;
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->typed) {
      fn->number_entry = number_entry(fn);
      fn->typed_index = !fn->needs_closure || fn->number_entry || shared_value_entry(fn)
                            ? (uint32_t)fn->index
                            : first + count++;
    }
  }
  return count;
}

/* Like any C compiler, a unit keeps only the internal-linkage functions that
 * something can reach. Header libraries define their routines as static
 * inline functions; lowering every one of them would decode, compile and
 * allocate an initializer closure for code no body calls, in each image that
 * carries the unit. The walk mirrors prescan_expr and prescan_stmt. */
enum { WRITE_PRINTF, WRITE_PUTS, WRITE_PUTCHAR, READ_GETCHAR, C99_CONSOLE_COUNT };

enum { PIECE_BYTE, PIECE_TEXT, PIECE_UNSIGNED, PIECE_INT, PIECE_COUNT };

/* Beyond this many pieces one shared formatter makes the smaller image. */
enum { PRINT_PIECES = 48 };

typedef struct {
  C99 *c;
  int scanning;
  int initializing, startup_call;
  int track_jumps;
  CJumpFlow *caller, *jumping;
  C99 **owners;
  CFn **pending;
  size_t count, capacity;
  CVar *printf_var;
  CFn *plain, *format;
  int plain_calls;

  /* The SDK's console functions, each with a form that needs no FILE. A direct
     call waits until every other use of the standard streams has been seen. */
  struct {
    CVar *var;
    CFn *direct;
    int called;
  } console[C99_CONSOLE_COUNT];

  CVar *output;
  CFn *at_exit, *exit_handlers;
  /* printf statements with a plain format, a matching argument for each
     conversion and an unused result. */
  CStmt **prints;
  size_t print_count, print_capacity, print_pieces;
  CVar *pieces[PIECE_COUNT];
} Reach;

static void reach_stmt(Reach *r, CStmt *s);

static void reach_function(Reach *r, CFn *fn) {
  if (!fn || !fn->defined || fn->reached) {
    return;
  }
  fn->reached = 1;
  if (r->track_jumps) {
    fn->jump_flow = source_alloc(&r->c->frontend->arena, sizeof *fn->jump_flow);
  }
  if (r->count == r->capacity) {
    r->capacity = r->capacity ? r->capacity * 2 : 64;
    r->pending = resize_array(r->pending, r->capacity, sizeof *r->pending);
    if (r->scanning) {
      r->owners = resize_array(r->owners, r->capacity, sizeof *r->owners);
    }
  }
  if (r->scanning) {
    r->owners[r->count] = r->c;
  }
  r->pending[r->count++] = fn;
}

/* Include static definitions and synthesized entry points. The parser can
 * rename main, so file-scope variable names alone are insufficient. */
static CFn *local_function(C99 *c, const char *name) {
  struct CLinkIndex *index =
      c->local_functions ? c->local_functions : index_functions(c, 1);
  size_t i = next_function(index, 0, link_key(name), name);
  return i < index->count ? index->entries[i].fn : NULL;
}

/* A block-scope or forward declaration may name the definition without
   carrying it; resolve the name in the unit as the lowering would. */
static CFn *named_function(C99 *c, CVar *var) {
  if (var->function) {
    return var->function;
  }
  if (var->definition && var->definition->function) {
    return var->definition->function;
  }
  return local_function(c, var->name);
}

/* Inspect the format only for direct calls to the SDK's own printf.
 * Unknown storage, width, precision and length modifiers need __print. */
static int plain_format(CExpr *arg) {
  size_t length;
  const char *fmt = constant_ascii(arg, &length);
  if (!fmt) {
    return 0;
  }
  for (size_t i = 0; i < length; i++) {
    if (fmt[i] == '%' && (++i == length || !strchr("diuoxXcs%", fmt[i]))) {
      return 0;
    }
  }
  return 1;
}

static void reach_expr(Reach *r, CExpr *e);

/* Evaluating the expression can neither print, exit nor change an object. */
static int quiet_expr(const CExpr *e) {
  if (!e) {
    return 1;
  }
  switch (e->kind) {
  case CX_INT:
  case CX_FLOAT:
  case CX_STRING:
  case CX_NAME:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return 1;
  case CX_MEMBER:
  case CX_CAST:
    return quiet_expr(e->a);
  case CX_INDEX:
  case CX_BINARY:
  case CX_LOGICAL:
  case CX_CONDITIONAL:
    return quiet_expr(e->a) && quiet_expr(e->b) && quiet_expr(e->c);
  default:
    return 0;
  }
}

/* Records a printf statement that can print its pieces one after another. */
static int reach_print(Reach *r, CStmt *s) {
  CExpr *call = s->expr;
  if (!call || call->kind != CX_CALL || call->a->kind != CX_NAME ||
      (CVar *)call->a->cast != r->printf_var || !call->args ||
      !plain_format(call->args)) {
    return 0;
  }
  size_t length, pieces = 0;
  const char *fmt = constant_ascii(call->args, &length);
  CExpr *arg = call->args->next;
  for (size_t i = 0; i < length; i++) {
    if (fmt[i] != '%' || fmt[++i] == '%') {
      pieces += !i || fmt[i - 1] == '%';
      continue;
    }
    if (!arg || (fmt[i] == 's'
                     ? arg->type->kind != C_POINTER
                     : !c99_is_integer(arg->type) || c99_is_wide_integer(arg->type))) {
      return 0;
    }
    arg = arg->next;
    pieces++;
  }
  if (r->print_count == r->print_capacity) {
    r->print_capacity = r->print_capacity ? r->print_capacity * 2 : 16;
    r->prints = resize_array(r->prints, r->print_capacity, sizeof *r->prints);
  }
  r->prints[r->print_count++] = s;
  r->print_pieces += pieces;
  for (arg = call->args; arg; arg = arg->next) {
    reach_expr(r, arg);
  }
  return 1;
}

static CExpr *print_node(Reach *r, const CExpr *at, int kind, CType *type) {
  CExpr *e = source_alloc(&r->c->frontend->arena, sizeof *e);
  *e = (CExpr){.kind = kind, .type = type, .line = at->line, .file = at->file};
  return e;
}

static CExpr *print_integer(Reach *r, const CExpr *at, CType *type, unsigned value) {
  CExpr *e = print_node(r, at, CX_INT, type);
  e->integer = value;
  return e;
}

/* Appends a call of one piece with an argument for each parameter. */
static CStmt **print_piece(Reach *r, CStmt **tail, const CStmt *s, int piece,
                           CExpr *value, unsigned base, int letter) {
  CVar *var = r->pieces[piece];
  CType *type = var->type;
  CExpr *name = print_node(r, s->expr, CX_NAME, type);
  name->text = var->name;
  name->cast = (CType *)var;
  CExpr *call = print_node(r, s->expr, CX_CALL, type->base);
  call->a = name;
  if (value->type != type->params[0] && value->kind != CX_STRING) {
    CExpr *cast = print_node(r, value, CX_CAST, type->params[0]);
    cast->cast = type->params[0];
    cast->a = value;
    value = cast;
  }
  value->next = NULL;
  call->args = value;
  if (piece == PIECE_UNSIGNED) {
    value->next = print_integer(r, s->expr, type->params[1], base);
    value->next->next = print_integer(r, s->expr, type->params[2], (unsigned)letter);
  }
  reach_function(r, var->function);
  CStmt *next = source_alloc(&r->c->frontend->arena, sizeof *next);
  *next = (CStmt){.kind = CS_EXPR, .expr = call, .line = s->line, .file = s->file};
  *tail = next;
  return &next->next;
}

/* Turns the statement into a block. C evaluates every argument before printf
 * prints, so arguments that can have an effect are kept in locals first. */
static void expand_print(Reach *r, CStmt *s) {
  Arena *arena = &r->c->frontend->arena;
  CExpr *call = s->expr, *args = call->args->next;
  size_t length;
  const char *fmt = constant_ascii(call->args, &length);
  CStmt *list = NULL, **tail = &list;
  int quiet = 1;
  for (CExpr *arg = args; arg; arg = arg->next) {
    quiet = quiet && quiet_expr(arg);
  }
  if (!quiet && (args->next || fmt[0] != '%' || fmt[1] == '%')) {
    CExpr **link = &args;
    for (CExpr *arg = args, *next; arg; arg = next) {
      next = arg->next;
      CVar *var = source_alloc(arena, sizeof *var);
      *var = (CVar){.name = "",
                    .type = arg->type,
                    .init = arg,
                    .slot = -1,
                    .defined = 1,
                    .line = arg->line,
                    .file = arg->file,
                    .unit = r->c};
      CStmt *entry = source_alloc(arena, sizeof *entry);
      *entry = (CStmt){
          .kind = CS_DECL, .expr = (CExpr *)var, .line = s->line, .file = s->file};
      CStmt *decl = source_alloc(arena, sizeof *decl);
      *decl = *entry;
      decl->expr = NULL;
      decl->list = entry;
      *tail = decl;
      tail = &decl->next;
      CExpr *name = print_node(r, arg, CX_NAME, arg->type);
      name->text = var->name;
      name->cast = (CType *)var;
      *link = name;
      link = &name->next;
      arg->next = NULL;
    }
  }
  char *text = source_alloc(arena, length + 1);
  size_t used = 0;
  for (size_t i = 0; i <= length; i++) {
    int conversion = i < length && fmt[i] == '%' ? fmt[++i] : 0;
    if (i < length && (!conversion || conversion == '%')) {
      text[used++] = fmt[i];
      continue;
    }
    if (used == 1) {
      tail = print_piece(
          r, tail, s, PIECE_BYTE,
          print_integer(r, call, c99_int_type(C_INT), (unsigned char)text[0]), 0, 0);
    } else if (used) {
      CExpr *literal =
          print_node(r, call, CX_STRING, r->pieces[PIECE_TEXT]->type->params[0]);
      char *copy = source_alloc(arena, used + 1);
      memcpy(copy, text, used);
      copy[used] = 0;
      literal->text = copy;
      literal->length = used;
      tail = print_piece(r, tail, s, PIECE_TEXT, literal, 0, 0);
    }
    used = 0;
    if (conversion) {
      CExpr *arg = args;
      args = args->next;
      int piece = conversion == 's'                        ? PIECE_TEXT
                  : conversion == 'c'                      ? PIECE_BYTE
                  : conversion == 'd' || conversion == 'i' ? PIECE_INT
                                                           : PIECE_UNSIGNED;
      unsigned base = conversion == 'o' ? 8 : (conversion | 32) == 'x' ? 16 : 10;
      int letter = conversion == 'X' ? 'A' : conversion == 'x' ? 'a' : 0;
      tail = print_piece(r, tail, s, piece, arg, base, letter);
    }
  }
  s->kind = CS_BLOCK;
  s->expr = NULL;
  s->list = list;
}

/* A file-scope static object needs storage and its initial value only when a
 * reachable body or initial value names it. */
static void reach_object(Reach *r, CVar *var) {
  while (var && !var->reached) {
    var->reached = 1;
    if (var->is_global || var->storage) {
      reach_expr(r, var->init);
    }
    var = var->definition;
  }
}

static void may_jump(Reach *r, CJumpFlow *flow) {
  if (!flow->may_jump) {
    flow->may_jump = 1;
    flow->next = r->jumping;
    r->jumping = flow;
  }
}

static void reach_expr(Reach *r, CExpr *e) {
  if (!e) {
    return;
  }
  /* Deferred initializers may read other objects without entering a C
   * function. Track calls independently of static_data's ordering rules. */
  if (r->initializing && e->kind == CX_CALL) {
    r->startup_call = 1;
  }
  /* A typedef or an unused header routine cannot require a prototype.
   * Check live references, including indirect calls and initializers. */
  if (!r->scanning && !r->c->uses_value_api &&
      (e->kind == CX_NAME || (e->kind == CX_CALL && e->a->kind == CX_NAME))) {
    CVar *v = (CVar *)(e->kind == CX_NAME ? e : e->a)->cast;
    const char *name = v->name;
    if (name && (!strcmp(name, "zx_service") ||
                 (!strncmp(name, "__zxv_", 6) && strcmp(name, "__zxv_c_stream") &&
                  strcmp(name, "__zxv_c_terminate") && strcmp(name, "__zxv_now") &&
                  strcmp(name, "__zxv_c_setjmp") && strcmp(name, "__zxv_c_longjmp")))) {
      r->c->uses_value_api = 1;
    }
  }
  if (r->caller && e->kind == CX_CALL &&
      (e->a->kind != CX_NAME || ((CVar *)e->a->cast)->type->kind != C_FUNCTION)) {
    may_jump(r, r->caller);
  }
  if (r->scanning && e->kind == CX_NAME) {
    CVar *var = (CVar *)e->cast;
    if (var->type->kind == C_FUNCTION) {
      CFn *fn = named_function(r->c, var);
      SourceModule *owner = r->c->module;
      if (!fn || !fn->defined) {
        fn = linked_function(r->c, var->name, var->type, &owner);
      }
      C99 *previous = r->c;
      r->c = owner->c99;
      reach_function(r, fn);
      r->c = previous;
      /* Include address-taken references conservatively. Calls through a
         pointer above can invoke callbacks outside this graph. */
      if (r->caller && !r->caller->may_jump) {
        if (fn && fn->jump_flow && (var->function == fn || !fn->is_static)) {
          CCaller *edge = source_alloc(&previous->frontend->arena, sizeof *edge);
          edge->flow = r->caller;
          edge->next = fn->jump_flow->callers;
          fn->jump_flow->callers = edge;
        } else {
          int special = builtin_special(var->name);
          if (fn || special < SPECIAL_FABS || special > SPECIAL_FREE) {
            may_jump(r, r->caller);
          }
        }
      }
    }
    return;
  }
  if (!r->scanning && e->kind == CX_CALL && e->a->kind == CX_NAME &&
      ((CVar *)e->a->cast)->type->kind == C_FUNCTION) {
    CVar *var = (CVar *)e->a->cast;
    int helper = closure_helper(var->name);
    CExpr *target = e->args;
    if (helper == HELPER_VALUE_BIND && target && target->kind == CX_NAME &&
        ((CVar *)target->cast)->type->kind == C_FUNCTION && target->next &&
        !target->next->next && target->next->type->kind == C_VALUE) {
      CFn *fn = named_function(r->c, (CVar *)target->cast);
      if (fn && fn->defined && fn->is_static && !fn->reads_arguments &&
          fn->type->param_count == 2 && shared_value_entry(fn)) {
        e->bound_target = fn;
        fn->bound_entry = UINT32_MAX; /* reserve an entry when assigning indices */
        reach_function(r, fn);
        CExpr *context = target->next;
        if (context->kind == CX_NAME) {
          CVar *local = (CVar *)context->cast;
          if (local->init && !local->storage && !local->is_global &&
              !variable_memory(local)) {
            local->bound_context = 1;
          }
        }
        reach_expr(r, context);
        return;
      }
    }
    if (helper >= 0) {
      r->c->helper_mask |= 3u << helper;
    } else if (!strcmp(var->name, "__zxv_as_number")) {
      r->c->helper_mask |= 1u << HELPER_NUMBER;
    } else if (!strcmp(var->name, "__zxv_less_equal")) {
      r->c->helper_mask |= 1u << HELPER_ORDER;
    }
    /* Direct calls use the typed body. Defer only known plain printf calls
     * until all function-pointer and formatter uses have been seen. */
    int operation = 0;
    while (operation < C99_CONSOLE_COUNT && var != r->console[operation].var) {
      operation++;
    }
    if (var == r->printf_var && e->args && plain_format(e->args)) {
      r->plain_calls = 1;
    } else if (operation == WRITE_PUTS || operation == WRITE_PUTCHAR ||
               operation == READ_GETCHAR) {
      r->console[operation].called = 1;
    } else {
      CFn *target = named_function(r->c, var);
      if (target && target->direct_sites < 2) {
        target->direct_sites++;
      }
      reach_function(r, target);
    }
    for (CExpr *arg = e->args; arg; arg = arg->next) {
      reach_expr(r, arg);
    }
    return;
  }
  if (!r->scanning && e->kind == CX_ASSIGN && e->a->kind == CX_NAME) {
    ((CVar *)e->a->cast)->reassigned = 1;
  }
  switch (e->kind) {
  case CX_NAME: {
    CVar *var = (CVar *)e->cast;
    if (var->type->kind == C_FUNCTION) {
      CFn *fn = named_function(r->c, var);
      if (fn) {
        fn->needs_closure = 1;
        reach_function(r, fn);
      }
    } else {
      reach_object(r, var);
    }
    return;
  }
  case CX_STRING:
  case CX_INT:
  case CX_FLOAT:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return;
  case CX_COMPOUND:
    reach_expr(r, e->b);
    return;
  case CX_INITIALIZER:
    for (CExpr *item = e->args; item; item = item->next) {
      reach_expr(r, item);
    }
    return;
  case CX_DESIGNATED:
    reach_expr(r, e->c);
    return;
  case CX_MEMBER:
    reach_expr(r, e->a);
    return;
  default:
    reach_expr(r, e->a);
    reach_expr(r, e->b);
    reach_expr(r, e->c);
    for (CExpr *arg = e->args; arg; arg = arg->next) {
      reach_expr(r, arg);
    }
    return;
  }
}

static void reach_stmt(Reach *r, CStmt *s) {
  if (!s) {
    return;
  }
  switch (s->kind) {
  case CS_BLOCK:
    for (CStmt *n = s->list; n; n = n->next) {
      reach_stmt(r, n);
    }
    break;
  case CS_DECL:
    for (CStmt *n = s->list; n; n = n->next) {
      CVar *var = (CVar *)n->expr;
      if (var) {
        r->initializing = r->scanning && var->storage == 1;
        reach_expr(r, var->init);
        r->initializing = 0;
      }
    }
    break;
  case CS_EXPR:
    if (r->scanning || !reach_print(r, s)) {
      reach_expr(r, s->expr);
    }
    break;
  case CS_RETURN:
    reach_expr(r, s->expr);
    break;
  case CS_IF:
  case CS_WHILE:
  case CS_DO:
  case CS_SWITCH:
    reach_expr(r, s->expr);
    reach_stmt(r, s->body);
    reach_stmt(r, s->else_body);
    break;
  case CS_FOR:
    reach_stmt(r, s->list);
    reach_expr(r, s->expr);
    if (s->else_body) {
      reach_expr(r, s->else_body->expr);
    }
    reach_stmt(r, s->body);
    break;
  case CS_LABEL:
  case CS_CASE:
  case CS_DEFAULT:
    reach_stmt(r, s->body);
    break;
  default:
    break;
  }
}

static void reach_pending(Reach *r) {
  while (r->count) {
    reach_stmt(r, r->pending[--r->count]->body);
  }
}

/* Only a closed C executable can discard public definitions. Keep the
 * usual per-unit pass for indirect runtime hooks and local optimizations.
 * A scan does not rewrite expressions or allocate helper slots. */
static int whole_program(Frontend *f) {
  const char *const *d = f->c_defines;
  while (d && *d && strcmp(*d, "ZIRAN_C_WHOLE_PROGRAM")) {
    if (!strcmp(*d, "-I") || !strcmp(*d, "-include")) {
      d++;
    }
    d++;
  }
  return d && *d;
}

/* Publishing a callback stores a closure without calling it. Only accept
 * a complete sequence of direct exports, including for optional bindings
 * whose factories may have side effects when the export is retained. */
static int data_initializer(C99 *c) {
  if (!c->initializer) {
    return 1;
  }
  CExport *binding = c->exports;
  for (CStmt *s = c->initializer->body->list; s; s = s->next) {
    if (!binding || s->kind != CS_EXPR || s->expr != binding->call ||
        !intrinsic_call(c, binding->call) ||
        !pure_export_value(c, binding->call->args->next)) {
      return 0;
    }
    binding = binding->next;
  }
  return !binding;
}

static void executable_roots(C99 *c) {
  Frontend *f = c->frontend;
  if (!whole_program(f) || !f->entry->c99 || !local_function(f->entry->c99, "main")) {
    return;
  }
  Reach scan = {.scanning = 1, .initializing = 1};
  int shared = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (!m->c99) {
      return;
    }
    C99 *unit = m->c99;
    shared |= frontend_shared_file(f, (uint32_t)m->index);
    if (scope_var(unit, unit->file_scope, "__zxv_c_setjmp")) {
      scan.track_jumps = 1;
    }
  }
  if (shared) {
    scan.track_jumps = 0;
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    C99 *unit = scan.c = m->c99;
    for (CFn *fn = unit->functions; fn; fn = fn->next) {
      if (!fn->defined) {
        continue;
      }
      if (!fn->is_static) {
        linked_function(unit, fn->name, fn->type, NULL);
      }
      if ((unit->exports && !fn->is_static) || fn == unit->initializer ||
          !strcmp(fn->name, "main") || !strncmp(fn->name, "__zxv_", 6) ||
          (fn->is_static && !strncmp(fn->name, "__c_", 4))) {
        reach_function(&scan, fn);
      }
    }
    for (CVar *v = unit->file_scope->vars; v; v = v->next) {
      if (v->type->kind != C_FUNCTION) {
        reach_expr(&scan, v->init);
      }
    }
  }
  scan.initializing = 0;
  while (scan.count) {
    CFn *fn = scan.pending[--scan.count];
    scan.c = scan.owners[scan.count];
    scan.caller = fn->jump_flow;
    reach_stmt(&scan, fn->body);
  }
  /* Visit each affected function once, including recursive components. */
  while (scan.jumping) {
    CJumpFlow *flow = scan.jumping;
    scan.jumping = flow->next;
    for (CCaller *edge = flow->callers; edge; edge = edge->next) {
      may_jump(&scan, edge->flow);
    }
  }
  free(scan.pending);
  free(scan.owners);
  for (SourceModule *m = f->modules; m; m = m->next) {
    C99 *unit = m->c99;
    unit->data_startup = !shared && !scan.startup_call && data_initializer(unit) &&
                         !m->javascript_json && !m->javascript_regexp;
    for (CFn *fn = unit->functions; fn; fn = fn->next) {
      if (!fn->is_static && !fn->reached) {
        fn->defined = 0;
      }
      fn->reached = 0;
    }
  }
}

/* Roots: external functions, the module initializer, main, the runtime hooks
   the lowering finds by name and every file-scope initializer. An unreached
   function is dropped as if never defined: no ID, slot, closure or body. */
static void drop_unreachable(C99 *c) {
  Reach r = {.c = c};
  CFn *attach = NULL, *resolver = NULL;
  CFn *mapping = NULL, *page_address = NULL;
  CFn *alt_stack = NULL, *alt_frame = NULL;
  const char *root = c->frontend->compiler_root;
  size_t root_len = strlen(root);
  static const char *const console[] = {"printf", "puts", "putchar", "getchar"};
  static const char *const direct[] = {"__c_printf_direct", "__c_puts_direct",
                                       "__c_putchar_direct", "__c_getchar_direct"};
  static const char *const pieces[] = {"__c_putchar_direct", "__c_print_text",
                                       "__c_print_unsigned", "__c_print_int"};
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    if (!strcmp(var->name, "__sF")) {
      r.output = var;
    }
    CFn *fn = var->function;
    if (!fn || !fn->is_static || !fn->defined || strncmp(fn->file, root, root_len)) {
      continue;
    }
    const char *path = fn->file + root_len;
    if (!strcmp(path, "/src/compiler/frontends/c99/include/__signal_stack.h")) {
      if (!strcmp(fn->name, "sigaltstack")) {
        alt_stack = fn;
      }
      if (!strcmp(fn->name, "__c_alt_frame")) {
        alt_frame = fn;
      }
    } else if (!strcmp(path, "/src/compiler/frontends/c99/include/__mapping.h")) {
      if (!strcmp(fn->name, "mmap64")) {
        mapping = fn;
      } else if (!strcmp(fn->name, "__c_page_address")) {
        page_address = fn;
      }
    } else if (!strcmp(path, "/src/compiler/frontends/c99/include/__page_state.h") &&
               !strcmp(fn->name, "__c_page_span")) {
      c->page_span = fn;
    } else if (!strcmp(path, "/src/compiler/frontends/c99/include/sys/shm.h")) {
      if (!strcmp(fn->name, "shmat")) {
        attach = fn;
      } else if (!strcmp(fn->name, "__c_view_address")) {
        resolver = fn;
      }
    } else if (!strcmp(path, "/src/compiler/frontends/c99/include/stdio.h")) {
      if (!strcmp(fn->name, "printf")) {
        r.printf_var = var;
      } else if (!strcmp(fn->name, "__c_printf_plain")) {
        r.plain = fn;
      }
      for (int i = 0; i < C99_CONSOLE_COUNT; i++) {
        if (!strcmp(fn->name, console[i])) {
          r.console[i].var = var;
        } else if (!strcmp(fn->name, direct[i])) {
          r.console[i].direct = fn;
        }
      }
      for (int i = 0; i < PIECE_COUNT; i++) {
        if (!strcmp(fn->name, pieces[i])) {
          r.pieces[i] = var;
        }
      }
    } else if (!strcmp(path, "/src/compiler/frontends/c99/include/stdlib.h")) {
      if (!strcmp(fn->name, "__c_register_exit")) {
        r.at_exit = fn;
      } else if (!strcmp(fn->name, "__c_run_exit_handlers")) {
        r.exit_handlers = fn;
      }
    } else if (!strcmp(fn->name, "__print") &&
               !strcmp(path, "/src/compiler/frontends/c99/include/__format.h")) {
      r.format = fn;
    }
  }
  if (!r.plain || !r.format) {
    r.printf_var = NULL;
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (!fn->is_static || fn == c->initializer || !strcmp(fn->name, "main") ||
        !strcmp(fn->name, "__zxv_c_setjmp")) {
      fn->needs_closure = fn != c->initializer;
      reach_function(&r, fn);
    }
  }
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    if (var->type->kind != C_FUNCTION && var->storage != 1) {
      reach_object(&r, var);
    }
  }
  reach_pending(&r);
  if (alt_stack && alt_stack->reached && alt_frame) {
    c->alt_frame = alt_frame;
    reach_function(&r, alt_frame);
    reach_pending(&r);
  }
  if (mapping && mapping->reached && page_address) {
    c->page_address = page_address;
    reach_function(&r, page_address);
    reach_pending(&r);
  }
  if (attach && attach->reached && resolver) {
    c->view_address = resolver;
    reach_function(&r, resolver);
    reach_pending(&r);
  }
  /* Plain callbacks and both C++ destructor stacks share this registration path. */
  if (r.at_exit && r.exit_handlers && r.at_exit->reached) {
    r.exit_handlers->needs_closure = 1;
    reach_function(&r, r.exit_handlers);
    reach_pending(&r);
  }
  /* A unit that formats some other way already carries the stream. */
  int stream = !r.output || r.output->reached || !r.format || r.format->reached;
  if (!stream && !r.plain_calls && r.print_pieces <= PRINT_PIECES) {
    for (size_t i = 0; i < r.print_count; i++) {
      expand_print(&r, r.prints[i]);
    }
  } else if (r.print_count) {
    r.plain_calls = 1;
  }
  free(r.prints);
  r.console[WRITE_PRINTF].called = !stream && r.plain_calls;
  r.plain_calls = stream && r.plain_calls;
  reach_pending(&r);
  for (int i = 0; i < C99_CONSOLE_COUNT; i++) {
    if (r.console[i].called) {
      r.console[i].called = 0;
      if (!stream) {
        r.console[i].var->function = r.console[i].direct;
      }
      reach_function(&r, r.console[i].var->function);
      reach_pending(&r);
      /* One console function can call another. */
      i = -1;
    }
  }
  if (r.plain_calls && !r.printf_var->function->reached) {
    /* Keep one formatter per unit. An escaped printf was already reached. */
    if (!r.format->reached) {
      r.printf_var->function = r.plain;
    }
    reach_function(&r, r.printf_var->function);
    reach_pending(&r);
  }
  free(r.pending);
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && !fn->reached) {
      fn->defined = 0;
    }
  }
}

#include "only_reads.h"

/* A single ordinary translation unit can settle its own roots before
 * library discovery. Whole-program scans need the complete module list. */
int c99_reach_local(C99 *c) {
  if (!c->uses_value_api || whole_program(c->frontend)) {
    return 0;
  }
  c->uses_value_api = 0;
  drop_unreachable(c);
  return 1;
}

void c99_prepare(C99 *c, int reached) {
  ZxProgram *p = &c->frontend->runtime->program;
  if (!reached) {
    if (!c->link_index) {
      executable_roots(c);
    }
    drop_unreachable(c);
  }
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    if (var->type->kind == C_FUNCTION || (var->storage != 1 && var->storage != 2) ||
        (var->storage == 1 && !var->reached)) {
      continue;
    }
    if (var->storage == 2) {
      link_data(c, var);
    }
    if (var->defined && (!var->definition || var->definition == var)) {
      c->file_static_bytes = static_place_var(c, c->file_static_bytes, var);
    }
  }
  c->function_base = p->function_count;
  c->function_count = helper_offset(c, HELPER_COUNT);
  c->reserved_slots = SLOT_HELPERS + c->function_count;
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined) {
      if (fn->needs_closure) {
        fn->slot = (int)c->reserved_slots++;
      }
      fn->index = (int)(c->function_base + c->function_count++);
      if (fn->bound_entry) {
        fn->bound_entry = c->function_base + c->function_count++;
      }
      if (!fn->is_static) {
        linked_function(c, fn->name, fn->type, NULL);
      }
    }
  }
  /* A sibling can use a C export indirectly before its owner is lowered.
   * Reserve the slots after the closures, in the same order as the writes. */
  for (CExport *binding = c->exports; binding; binding = binding->next) {
    Symbol *s = frontend_find(c->module->scope, binding->name, 0);
    binding->call->integer = c->reserved_slots++;
    s->slot = (int)binding->call->integer;
  }
  /* The initializer follows the functions, then the static base accessor. */
  ZxModule *module = &p->modules[c->module->index];
  module->init = c->function_base + c->function_count;
  uint32_t first = module->init + 2;
  p->function_count += c->function_count + 2 + typed_functions(c, first);
  p->functions = resize_array(p->functions, p->function_count, sizeof *p->functions);
}

/* The ZX function of a C function, known once the unit is prepared, or -1. */
int c99_function_index(void *unit, const char *name) {
  CFn *fn = unit ? local_function(unit, name) : NULL;
  return fn ? fn->index : -1;
}

static void c99_exports(C99 *c, CModule *mod);

void c99_lower(C99 *c) {
  Frontend *f = c->frontend;
  SourceModule *m = c->module;
  ZxProgram *p = &f->runtime->program;
  ZxModule *zm = &p->modules[m->index];
  CModule cm = {.frontend = f,
                .module = m,
                .c = c,
                .program = p,
                .zm = zm,
                .own = own_module(f, m),
                .static_bytes = c->file_static_bytes};
  CModule *mod = &cm;
  mod->shared_module = (uint32_t)m->index;
  /* Memory hooks can also call C during startup. */
  mod->data_startup = c->data_startup;
  for (SourceModule *unit = f->modules; unit; unit = unit->next) {
    C99 *parsed = unit->c99;
    if (!parsed || !parsed->data_startup || parsed->alt_frame || parsed->page_address ||
        parsed->view_address) {
      mod->data_startup = 0;
    }
    if (!parsed || separate_files(c, parsed)) {
      continue;
    }
    if ((uint32_t)unit->index < mod->shared_module) {
      mod->shared_module = (uint32_t)unit->index;
    }
    if (parsed->alt_frame && (!mod->alt_unit || parsed == c)) {
      mod->alt_unit = parsed;
    }
    if (parsed->page_address && (!mod->page_unit || parsed == c)) {
      mod->page_unit = parsed;
    }
    if (parsed->view_address && (!mod->view_unit || parsed == c)) {
      mod->view_unit = parsed;
    }
    CVar *exit = scope_var(parsed, parsed->file_scope, "__c_run_exit_handlers");
    if (exit && exit->function && exit->function->defined &&
        exit->function->needs_closure) {
      mod->exit_handlers = exit->function;
    }
    if (scope_var(parsed, parsed->file_scope, "__zxv_c_setjmp")) {
      mod->nonlocal_jumps = 1;
    }
  }
  if (mod->nonlocal_jumps) {
    unit_jumps(c);
  }
  /* Statics first: file-scope storage and every string literal in bodies. */
  size_t static_count = 0;
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    static_count++;
  }
  CVar **statics = resize_array(NULL, static_count, sizeof *statics);
  size_t static_index = static_count;
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    statics[--static_index] = var;
  }
  for (size_t i = 0; i < static_count; i++) {
    CVar *var = statics[i];
    if (var->slot >= 0) {
      static_register_var(mod, var, var->init);
      prescan_static_data(mod, var);
    }
  }
  free(statics);
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && fn->body) {
      prescan_stmt(mod, fn->body);
    }
  }
  group_static_strings(mod);
  uint32_t function_base = c->function_base;
  /* Helpers, closures and public exports already have stable slots. */
  mod->slots = c->reserved_slots;
  /* A private zero-initialized pointer whose own address never escapes can
   * keep its two components in module slots. Keep the static layout intact
   * for every addressable neighbour, including integer/pointer round trips. */

  for (CStatic *s = mod->statics; s; s = s->next) {
    if (s->var && linear_promotable(s->var)) {
      s->var->pointer_slot = mod->slots++;
    }
  }
  /* The linker reserved the complete function table before lowering. */
  uint32_t index = function_base;
  for (int helper = 0; helper < HELPER_COUNT; helper++) {
    if (c->helper_mask & (1u << helper)) {
      emit_helper(mod, helper, index++, NULL);
    }
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->typed) {
      emit_linear_body(mod, fn);
      if (fn->bound_entry) {
        emit_helper(mod, HELPER_VALUE_CALLBACK, fn->bound_entry, fn);
      }
      if (fn->typed_index != (uint32_t)fn->index) {
        emit_linear_entry(mod, fn);
      }
    }
  }
  uint32_t init_index = zm->init;
  /* The initializer can be entered early by another C unit or normally by
   * the loader. Both paths share the same globals and run this body once. */
  InitFn init;
  init.base.name = "__c_init";
  init.base.type = c99_new_type(c, C_FUNCTION);
  init.base.type->base = c99_int_type(C_VOID);
  init.base.params = NULL;
  init.base.body = NULL;
  init.base.line = 1;
  init.base.file = m->path;
  init.base.slot = 0;
  init.base.is_static = 1;
  init.base.defined = 1;
  init.base.index = (int)init_index;
  init.base.next = NULL;
  emit_linear_init(mod, &init.base, init_index);
  emit_linear_static(mod, &init.base, init_index + 1, init_index);
  zm->slots = mod->slots;
  zm->types = resize_array(NULL, zm->slots, 1);
  memset(zm->types, 0, zm->slots);
  zm->types[SLOT_STATIC_BLOCK] = ZX01_I64;
  memset(zm->types + SLOT_JUMP_FRAME, ZX01_I32, SLOT_HELPERS - SLOT_JUMP_FRAME);
  /* Read after every call that may jump. Only an i64 slot is stored as it is. */
  zm->types[SLOT_JUMPING] = ZX01_I64;
  memset(zm->types + SLOT_RESULT, ZX01_I64, SLOT_HELPERS - SLOT_RESULT);
  for (CStatic *s = mod->statics; s; s = s->next) {
    if (s->var && s->var->pointer_slot) {
      uint32_t kind = linear_kind(&(Emit){.m = mod}, s->var->type);
      zm->types[s->var->pointer_slot] =
          (unsigned char)linear_slot_kind(kind == ZX01_DYN ? 0 : kind);
    }
  }
  c99_exports(c, mod);
  free(mod->literal_slots);
  for (CStatic *s = mod->statics; s; s = s->next) {
    if (s->var) {
      s->var->static_entry = NULL;
    }
    words_free(&s->users);
  }
}

static void c99_exports(C99 *c, CModule *mod) {
  Frontend *f = c->frontend;
  SourceModule *m = c->module;
  ZxModule *zm = mod->zm;
  if (c->exports) {
    for (CFn *fn = c->functions; fn; fn = fn->next) {
      if (fn->defined && !fn->is_static) {
        frontend_find(m->scope, fn->name, 0)->slot = fn->slot;
      }
    }
    frontend_exports(f, m);
    return;
  }
  /* Exports: non-static defined functions. */
  size_t exports = 0;
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && !fn->is_static) {
      exports++;
    }
  }
  zm->exports = resize_array(NULL, exports ? exports : 1, sizeof *zm->exports);
  zm->export_count = 0;
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && !fn->is_static) {
      zm->exports[zm->export_count++] = (ZxExport){
          frontend_name(f, fn->name), (uint32_t)fn->slot, ZX_FUNCTION, UINT32_MAX};
    }
  }
}
