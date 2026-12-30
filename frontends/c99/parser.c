#include "c99.h"
#include "scope_lookup.h"
#include "../../core/profile.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Recursive-descent C99 parser producing typed expressions and statements.
 * Conversions required by the standard (promotions, usual arithmetic
 * conversions, array and function decay, assignment conversions) are inserted
 * here as explicit cast nodes so lowering stays mechanical. */

static CExpr *expression(C99 *c);
static CExpr *assignment_expression(C99 *c);
static CExpr *conditional_expression(C99 *c);
static CExpr *cast_expression(C99 *c);
static CExpr *unary_expression(C99 *c);
static CType *parse_type_name(C99 *c);
static CStmt *statement(C99 *c);
static CExpr *initializer(C99 *c, CType *type);
static size_t initializer_count(CExpr *init);
static void declaration(C99 *c, CStmt *block);
static CExpr *constant_expression(C99 *c);
static void declarator(C99 *c, CType *base, const char **name, CType **out);
static int storage_of(int keyword);
static CExpr *primary_expression(C99 *c);
static CStmt *compound_statement(C99 *c);
static CType *decay(C99 *c, CExpr *e);
static CExpr *cast_expr(C99 *c, CExpr *e, CType *target);
static CExpr *assign(C99 *c, CExpr *left, CExpr *right);
static void linux_attributes(C99 *c);
static int linux_specifier(C99 *c, CType **type, unsigned *qualifiers);
static int linux_type_start(const char *name);
static int known_number(C99 *c, CExpr *e);

/* The preprocessor appends one end token. Look ahead by one only after
 * matching a real token. No production consumes C_TOK_END. */
#define CURRENT_KIND(c) ((c)->at[0]->kind)

/* Failed probes leave the source position untouched. Only enter the
 * token consumer on a match. */
#define accept(c, k) (CURRENT_KIND(c) == (k) && consume(c))

static int consume(C99 *c) {
  const CTok *token = *c->at++;
  c->line = token->line;
  c->file = token->file;
  return 1;
}

static void expect(C99 *c, int k, const char *what) {
  if (!accept(c, k)) {
    const CTok *t = c->at[0];
    c99_error(c, c->line, c->file, "expected %s before %s", what,
              t->text ? t->text : "end of file");
  }
}

/* A statement starts at its first token, not at the one read last. */
static void begin_statement(C99 *c) {
  const CTok *t = c->at[0];
  if (t->kind != C_TOK_END) {
    c->line = t->line;
    c->file = t->file;
  }
}

static void *node_memory(C99 *c, size_t size) {
  return source_alloc(&c->frontend->arena, size);
}

/* Arena storage is zero-filled and never reused during a parse. Batch the
 * common nodes so that the portable parser only enters the allocator on
 * refill. Keep the unused tail small for short translation units. */
static CExpr *new_expr(C99 *c, int expr_kind) {
  if (!c->expr_left) {
    c->expr_left = c->count < 1024 ? 8 : 64;
    c->next_expr = node_memory(c, c->expr_left * sizeof *c->next_expr);
  }
  c->expr_left--;
  CExpr *e = c->next_expr++;
  e->kind = expr_kind;
  e->line = c->line;
  e->file = c->file;
  return e;
}

static CStmt *new_stmt(C99 *c, int stmt_kind) {
  if (!c->stmt_left) {
    c->stmt_left = c->count < 1024 ? 8 : 64;
    c->next_stmt = node_memory(c, c->stmt_left * sizeof *c->next_stmt);
  }
  c->stmt_left--;
  CStmt *s = c->next_stmt++;
  s->kind = stmt_kind;
  s->line = c->line;
  s->file = c->file;
  return s;
}

static CScope *push_scope(C99 *c) {
  if (!c->scope_left) {
    c->scope_left = c->count < 1024 ? 4 : 32;
    c->next_scope = node_memory(c, c->scope_left * sizeof *c->next_scope);
  }
  c->scope_left--;
  CScope *scope = c->next_scope++;
  scope->parent = c->scope;
  c->scope = scope;
  return scope;
}

static void pop_scope(C99 *c) {
  c->scope = c->scope->parent;
}

/* Small lexical scopes need no table. Larger scopes retain a separate index,
 * so parameter reversal and every declaration-order walk keep their semantics. */
static void scope_index(C99 *c, CScope *scope, CVar *var) {
  if (++scope->name_count <= 8) {
    return;
  }
  if (scope->name_count > scope->name_capacity * 3 / 4) {
    size_t capacity = scope->name_capacity ? scope->name_capacity * 2 : 32;
    CVar **slots = node_memory(c, capacity * sizeof *slots);
    for (CVar *v = scope->vars; v; v = v->next) {
      /* Only the first table and the new declaration need fresh hashes. */
      if (!scope->name_capacity || v == var) {
        v->name_hash = name_hash(v->name);
      }
      size_t at = v->name_hash & (capacity - 1);
      while (slots[at]) {
        at = (at + 1) & (capacity - 1);
      }
      slots[at] = v;
    }
    scope->name_slots = slots;
    scope->name_capacity = capacity;
    return;
  }
  var->name_hash = name_hash(var->name);
  size_t at = var->name_hash & (scope->name_capacity - 1);
  while (scope->name_slots[at]) {
    at = (at + 1) & (scope->name_capacity - 1);
  }
  scope->name_slots[at] = var;
}

/* Both declaration paths check this scope before inserting. File-scope
 * redeclarations have their own type and linkage diagnostics. */
static CVar *insert_var(C99 *c, CScope *scope, const char *name, CType *type,
                        int storage) {
  if (!c->var_left) {
    c->var_left = c->count < 1024 ? 4 : 32;
    c->next_var = node_memory(c, c->var_left * sizeof *c->next_var);
  }
  c->var_left--;
  CVar *v = c->next_var++;
  v->name = name;
  v->type = type;
  v->storage = storage;
  v->slot = -1;
  v->next = scope->vars;
  scope->vars = v;
  scope_index(c, scope, v);
  return v;
}

static CVar *declare_in(C99 *c, CScope *scope, const char *name, CType *type,
                        int storage) {
  if (scope->vars && scope_var(c, scope, name)) {
    c99_error(c, c->line, c->file, "redeclaration of %s", name);
  }
  return insert_var(c, scope, name, type, storage);
}

static CVar *declare(C99 *c, const char *name, CType *type, int storage) {
  return declare_in(c, c->scope, name, type, storage);
}

static CVar *lookup(C99 *c, const char *name) {
  for (CScope *s = c->scope; s; s = s->parent) {
    if (!s->vars) {
      continue;
    }
    CVar *v = scope_var(c, s, name);
    if (v) {
      return v;
    }
  }
  return NULL;
}

static CRecord *lookup_record(C99 *c, const char *tag) {
  for (CScope *s = c->scope; s; s = s->parent) {
    for (CRecord *r = s->records; r; r = r->next) {
      if (!strcmp(r->tag, tag)) {
        return r;
      }
    }
  }
  return NULL;
}

static int attribute_start(C99 *c) {
  return CURRENT_KIND(c) == C_TOK_NAME && !strcmp(c->at[0]->text, "__attribute__");
}

/* These two host compiler hints have no effect on ZX layout or linkage.
 * Never discard arbitrary attributes, especially those changing the ABI. */
static void declaration_hints(C99 *c) {
  if (c->linux_c) {
    linux_attributes(c);
    return;
  }
  while (attribute_start(c)) {
    consume(c);
    expect(c, '(', "'('");
    expect(c, '(', "'('");
    do {
      const CTok *hint = c->at[0];
      expect(c, C_TOK_NAME, "attribute name");
      if (strcmp(hint->text, "noinline") && strcmp(hint->text, "unused")) {
        c99_error(c, hint->line, hint->file, "unsupported C attribute %s", hint->text);
      }
    } while (accept(c, ','));
    expect(c, ')', "')'");
    expect(c, ')', "')'");
  }
}

/* True when the current token can begin declaration-specifiers (C99 6.7.2
 * ambiguity rule: type keywords, storage classes and typedef names start a
 * declaration rather than an expression statement). */
static int is_type_kind(C99 *c) {
  static const unsigned char specifier[C_KW_VALUE - C_KW_AUTO + 1] = {
      [C_KW_VOID - C_KW_AUTO] = 1,      [C_KW_CHAR - C_KW_AUTO] = 1,
      [C_KW_SHORT - C_KW_AUTO] = 1,     [C_KW_INT - C_KW_AUTO] = 1,
      [C_KW_LONG - C_KW_AUTO] = 1,      [C_KW_FLOAT - C_KW_AUTO] = 1,
      [C_KW_DOUBLE - C_KW_AUTO] = 1,    [C_KW_SIGNED - C_KW_AUTO] = 1,
      [C_KW_UNSIGNED - C_KW_AUTO] = 1,  [C_KW_COMPLEX - C_KW_AUTO] = 1,
      [C_KW_IMAGINARY - C_KW_AUTO] = 1, [C_KW_BOOL - C_KW_AUTO] = 1,
      [C_KW_VALUE - C_KW_AUTO] = 1,     [C_KW_STRUCT - C_KW_AUTO] = 1,
      [C_KW_UNION - C_KW_AUTO] = 1,     [C_KW_ENUM - C_KW_AUTO] = 1,
      [C_KW_CONST - C_KW_AUTO] = 1,     [C_KW_VOLATILE - C_KW_AUTO] = 1,
      [C_KW_TYPEDEF - C_KW_AUTO] = 1,   [C_KW_EXTERN - C_KW_AUTO] = 1,
      [C_KW_STATIC - C_KW_AUTO] = 1,    [C_KW_AUTO - C_KW_AUTO] = 1,
      [C_KW_REGISTER - C_KW_AUTO] = 1,  [C_KW_INLINE - C_KW_AUTO] = 1,
      [C_KW_NORETURN - C_KW_AUTO] = 1,
  };
  int kind = CURRENT_KIND(c);
  if (kind == C_TOK_NAME) {
    CVar *v = lookup(c, c->at[0]->text);
    return (v && v->storage == 3) || attribute_start(c) ||
           (c->linux_c && linux_type_start(c->at[0]->text));
  }
  unsigned index = (unsigned)kind - C_KW_AUTO;
  return index < sizeof specifier && specifier[index];
}

/* Constant expression evaluation over typed trees. */

static uint64_t const_integer_bits(uint64_t value, CType *type) {
  switch (type->kind) {
  case C_BOOL:
    return value != 0;
  case C_CHAR:
  case C_SCHAR:
    return (uint64_t)(int8_t)value;
  case C_UCHAR:
    return (uint8_t)value;
  case C_SHORT:
    return (uint64_t)(int16_t)value;
  case C_USHORT:
    return (uint16_t)value;
  case C_ENUM:
    if (type->count == 8 || type->is_unsigned) {
      return type->count == 8 ? value : (uint32_t)value;
    }
    /* fall through */
  case C_INT:
    return (uint64_t)(int32_t)value;
  case C_UINT:
    return (uint32_t)value;
  default:
    return value;
  }
}

static uint64_t const_eval(C99 *c, CExpr *e);

static uint64_t const_binary(C99 *c, CExpr *e) {
  uint64_t a = const_eval(c, e->a);
  uint64_t b = const_eval(c, e->b);
  int is_unsigned = e->a->type->is_unsigned;
  int64_t sa = (int64_t)a, sb = (int64_t)b;
  switch (e->op) {
  case '+':
    return a + b;
  case '-':
    return a - b;
  case '*':
    return a * b;
  case '/':
  case '%':
    if (!b) {
      c99_error(c, e->line, e->file, "division by zero in constant expression");
    }
    if (!is_unsigned && sa == INT64_MIN && sb == -1) {
      c99_error(c, e->line, e->file, "integer overflow in constant expression");
    }
    if (is_unsigned) {
      return e->op == '/' ? a / b : a % b;
    }
    return (uint64_t)(e->op == '/' ? sa / sb : sa % sb);
  case C_TOK_SHIFT_LEFT:
  case C_TOK_SHIFT_RIGHT:
    if (b >= c99_width(e->a->type) * 8) {
      c99_error(c, e->line, e->file, "shift count out of range in constant expression");
    }
    if (e->op == C_TOK_SHIFT_LEFT) {
      return a << b;
    }
    return is_unsigned ? a >> b : (uint64_t)(sa >> b);
  case '&':
    return a & b;
  case '^':
    return a ^ b;
  case '|':
    return a | b;
  case '<':
    return is_unsigned ? a < b : sa < sb;
  case '>':
    return is_unsigned ? a > b : sa > sb;
  case C_TOK_LESS_EQUAL:
    return is_unsigned ? a <= b : sa <= sb;
  case C_TOK_GREATER_EQUAL:
    return is_unsigned ? a >= b : sa >= sb;
  case C_TOK_EQUAL:
    return a == b;
  case C_TOK_NOT_EQUAL:
    return a != b;
  default:
    c99_error(c, e->line, e->file, "not a constant expression");
  }
}

static uint64_t const_eval(C99 *c, CExpr *e) {
  if (!c99_is_integer(e->type)) {
    c99_error(c, e->line, e->file, "constant expression requires an integer");
  }
  switch (e->kind) {
  case CX_INT:
    return const_integer_bits(e->integer, e->type);
  case CX_CAST:
    if (c->linux_c && e->a->kind == CX_CAST && e->a->type->kind == C_POINTER &&
        c99_is_integer(e->a->a->type)) {
      /* An integer on its way through a pointer, as offsetof does it by hand. */
      return const_integer_bits(const_eval(c, e->a->a), e->type);
    }
    if (e->a->kind == CX_FLOAT && e->type->kind == C_BOOL) {
      return e->a->number != 0;
    }
    if (e->a->kind == CX_FLOAT && e->a->number >= -0x1p63 && e->a->number < 0x1p64) {
      double value = e->a->number;
      uint64_t bits = value < 0 ? (uint64_t)(int64_t)value : (uint64_t)value;
      return const_integer_bits(bits, e->type);
    }
    return const_integer_bits(const_eval(c, e->a), e->type);
  case CX_POPCOUNT:
  case CX_CTZ: {
    uint64_t bits = const_eval(c, e->a), count = 0;
    if (e->kind == CX_CTZ) {
      if (!bits) {
        c99_error(c, e->line, e->file, "zero argument to trailing zero count");
      }
      bits = (bits & -bits) - 1;
    }
    while (bits) {
      bits &= bits - 1;
      ++count;
    }
    return count;
  }
  case CX_BSWAP: {
    uint64_t input = const_eval(c, e->a), result = 0;
    size_t bytes = c99_sizeof(c, e->type);
    for (size_t i = 0; i < bytes; ++i) {
      result = (result << 8) | (input & 255);
      input >>= 8;
    }
    return result;
  }
  case CX_UNARY: {
    uint64_t value = const_eval(c, e->a);
    switch (e->op) {
    case '+':
      return value;
    case '-':
      return const_integer_bits(0 - value, e->type);
    case '~':
      return const_integer_bits(~value, e->type);
    case '!':
      return !value;
    default:
      c99_error(c, e->line, e->file, "not a constant expression");
    }
  }
  case CX_BINARY:
    return const_integer_bits(const_binary(c, e), e->type);
  case CX_LOGICAL:
    if (e->op == C_TOK_LOGICAL_AND) {
      return const_eval(c, e->a) && const_eval(c, e->b);
    }
    return const_eval(c, e->a) || const_eval(c, e->b);
  case CX_CONDITIONAL:
    return const_eval(c, const_eval(c, e->a) ? e->b : e->c);
  case CX_SIZEOF_TYPE:
    return c99_sizeof(c, e->cast);
  default:
    c99_error(c, e->line, e->file, "not a constant expression");
  }
}

/* Static data may also contain addresses or dynamic initializers. Only
 * evaluate the subset guaranteed to be integer constants here. */
int c99_integer_literal(C99 *c, CExpr *e, uint64_t *bits) {
  if (e->kind == CX_INT ||
      (e->kind == CX_UNARY && e->a->kind == CX_INT &&
       (e->op == '-' || e->op == '+' || e->op == '~' || e->op == '!'))) {
    *bits = const_eval(c, e);
    return 1;
  }
  return 0;
}

static long long const_int(C99 *c, CExpr *e) {
  return (long long)const_eval(c, e);
}

static int static_assertion(C99 *c) {
  if (CURRENT_KIND(c) != C_TOK_NAME || strcmp(c->at[0]->text, "_Static_assert")) {
    return 0;
  }
  const CTok *start = c->at[0];
  consume(c);
  expect(c, '(', "'('");
  CExpr *test = constant_expression(c);
  if (c->linux_c && accept(c, ')')) {
    expect(c, ';', "';'");
    if (!const_int(c, test)) {
      c99_error(c, start->line, start->file, "static assertion failed");
    }
    return 1;
  }
  expect(c, ',', "','");
  const CTok *message = c->at[0];
  expect(c, C_TOK_STRING, "static assertion message");
  while (accept(c, C_TOK_STRING)) {
  }
  expect(c, ')', "')'");
  expect(c, ';', "';'");
  if (!c99_is_integer(test->type)) {
    c99_error(c, start->line, start->file,
              "static assertion requires an integer expression");
  }
  if (!const_int(c, test)) {
    c99_error(c, start->line, start->file, "static assertion failed: %.*s",
              (int)message->length, message->text);
  }
  return 1;
}

static CType *pointer_to(C99 *c, CType *base) {
  CType *t = c99_new_type(c, C_POINTER);
  t->base = base;
  return t;
}

static CType *array_of(C99 *c, CType *base, size_t count) {
  CType *t = c99_new_type(c, C_ARRAY);
  t->base = base;
  t->count = count;
  return t;
}

static CType *function_type(C99 *c, CType *result) {
  CType *t = c99_new_type(c, C_FUNCTION);
  t->base = result;
  return t;
}

static void add_param(C99 *c, CType *fn, CType *param) {
  size_t n = fn->param_count;
  if (!n || !(n & (n - 1))) {
    if (n > SIZE_MAX / 2 / sizeof *fn->params) {
      zx_error("too many function parameters");
    }
    CType **params = node_memory(c, (n ? 2 * n : 1) * sizeof *params);
    if (n) {
      memcpy(params, fn->params, n * sizeof *params);
    }
    fn->params = params;
    size_t *lines = node_memory(c, (n ? 2 * n : 1) * sizeof *lines);
    if (n) {
      memcpy(lines, fn->param_lines, n * sizeof *lines);
    }
    fn->param_lines = lines;
  }
  fn->param_lines[fn->param_count] = 0;
  fn->params[fn->param_count++] = param;
}

/* Keep the physical list for layout and positional initialization. Only records
 * with anonymous children need a separate list of addressable fields. */
static void record_fields(C99 *c, CRecord *record, size_t count, int promote) {
  CMember **tail = &record->fields;
  size_t capacity = 1;
  while (capacity < 2 * count) {
    capacity *= 2;
  }
  CMember *small[16] = {0};
  CMember **slots = capacity <= 16 ? small : calloc(capacity, sizeof *slots);
  if (!slots) {
    zx_error("out of memory");
  }
  for (CMember *m = record->members; m; m = m->next) {
    int nested = !m->name && !m->bit_field;
    for (CMember *field = nested ? m->type->record->fields : m; field;
         field = nested ? field->next : NULL) {
      if (!field->name) {
        continue;
      }
      size_t slot = name_hash(field->name) & (capacity - 1);
      while (slots[slot]) {
        if (!strcmp(slots[slot]->name, field->name)) {
          if (slots != small) {
            free(slots);
          }
          c99_error(c, m->line, c->file, "duplicate member %s", field->name);
        }
        slot = (slot + 1) & (capacity - 1);
      }
      slots[slot] = field;
      if (promote) {
        CMember *copy = node_memory(c, sizeof *copy);
        *copy = *field;
        copy->next = NULL;
        if (nested) {
          copy->offset += m->offset;
          copy->in_union |= m->type->record->is_union;
        }
        *tail = copy;
        tail = &copy->next;
      }
    }
  }
  if (!promote) {
    record->fields = record->members;
  }
  if (slots != small) {
    free(slots);
  }
}

/* Parses one struct/union body after the keyword and optional tag. */
static CRecord *record_specifier(C99 *c, int is_union, const char *tag) {
  CRecord *record = NULL;
  if (tag) {
    record = lookup_record(c, tag);
    if (record && c->linux_c && (CURRENT_KIND(c) == '{' || CURRENT_KIND(c) == ';')) {
      /* A definition in a block hides an outer one. */
      CRecord *own = c->scope->records;
      while (own && own != record) {
        own = own->next;
      }
      record = own;
    }
    if (!record) {
      record = node_memory(c, sizeof *record);
      *record = (CRecord){.tag = tag, .is_union = is_union, .unit = c};
      record->next = c->scope->records;
      c->scope->records = record;
    } else if (record->is_union != is_union) {
      c99_error(c, c->line, c->file, "%s redeclared as %s", tag,
                is_union ? "union" : "struct");
    }
  } else {
    static int anonymous_count = 0;
    char tag_buffer[32];
    snprintf(tag_buffer, sizeof tag_buffer, "<anonymous.%d>",
             c->linux_c ? (int)c->anonymous_count++ : anonymous_count++);
    size_t length = strlen(tag_buffer);
    char *name = node_memory(c, length + 1);
    memcpy(name, tag_buffer, length + 1);
    record = node_memory(c, sizeof *record);
    *record = (CRecord){.tag = name, .is_union = is_union, .unit = c};
    record->next = c->scope->records;
    c->scope->records = record;
  }
  if (c->linux_c) {
    record->packed |= c->pending_packed;
    if (c->pending_align > record->least_align) {
      record->least_align = c->pending_align;
    }
    c->pending_packed = 0;
    c->pending_align = 0;
  }
  if (accept(c, '{')) {
    if (record->complete) {
      c99_error(c, c->line, c->file, "redefinition of %s %s",
                is_union ? "union" : "struct", tag ? tag : record->tag);
    }
    CMember **tail = &record->members;
    size_t count = 0;
    int promote = 0;
    const CAttributes outside = c->attributes;
    c->attributes = (CAttributes){0};
    while (!accept(c, '}')) {
      if (static_assertion(c)) {
        continue;
      }
      c->attributes = (CAttributes){0};
      /* Record declarations carry line annotations, so a member's line must
       * be the line its own tokens start on, not the previous token's. */
      size_t member_line = CURRENT_KIND(c) == C_TOK_END ? c->line : c->at[0]->line;
      int anonymous =
          (CURRENT_KIND(c) == C_KW_STRUCT || CURRENT_KIND(c) == C_KW_UNION) &&
          c->at[1]->kind == '{';
      CType *base = parse_type_name(c);
      if (!base) {
        c99_error(c, c->line, c->file, "member type expected");
      }
      const CAttributes specified = c->attributes;
      for (;;) {
        CType *member_type = NULL;
        const char *member_name = NULL;
        c->attributes = specified;
        declarator(c, base, &member_name, &member_type);
        int bit_field = accept(c, ':');
        unsigned bit_width = 0;
        if (bit_field) {
          long long width = const_int(c, constant_expression(c));
          size_t bits = c99_width(member_type) * 8;
          if (!c99_is_integer(member_type) || (bits > 32 && !c->linux_c) || width < 0 ||
              (unsigned long long)width > bits ||
              (member_type->kind == C_BOOL && width > 1) || (member_name && !width)) {
            c99_error(c, c->line, c->file, "invalid bit-field width or type");
          }
          bit_width = (unsigned)width;
        } else if (!member_name) {
          anonymous |= c->linux_c && base->kind == C_RECORD;
          if (!anonymous || member_type != base || CURRENT_KIND(c) != ';') {
            c99_error(c, c->line, c->file, "struct member needs a name");
          }
          promote = 1;
          for (CMember *field = base->record->fields; field; field = field->next) {
            count++;
          }
        }
        count++;
        if (c->linux_c) {
          linux_attributes(c);
        }
        for (CType *t = member_type; c->linux_c && t->kind == C_ARRAY; t = t->base) {
          if (t->length) {
            c99_error(
                c, member_line, c->file,
                "member %s is an array of variable length, which is not supported",
                member_name);
          }
        }
        CMember *m = node_memory(c, sizeof *m);
        *m = (CMember){.name = member_name,
                       .type = member_type,
                       .bit_field = bit_field,
                       .bit_width = bit_width,
                       .line = member_line,
                       .align = c->attributes.align,
                       .packed = c->attributes.packed};
        *tail = m;
        tail = &m->next;
        if (accept(c, ',')) {
          continue;
        }
        expect(c, ';', "';'");
        break;
      }
    }
    if (c->linux_c) {
      /* What stands behind the brace says something about the type. */
      c->attributes = (CAttributes){0};
      linux_attributes(c);
      record->packed |= c->attributes.packed;
      if (c->attributes.align > record->least_align) {
        record->least_align = c->attributes.align;
      }
    }
    c->attributes = outside;
    c99_complete_record(c, record);
    record_fields(c, record, count, promote);
  }
  return record;
}

static CType *enum_specifier(C99 *c) {
  CType *type = c99_new_type(c, C_ENUM);
  const char *tag = NULL;
  if (c->linux_c && attribute_start(c)) {
    c99_error(c, c->line, c->file, "attributes of an enum are not supported");
  }
  if (CURRENT_KIND(c) == C_TOK_NAME) {
    tag = (*c->at++)->text;
  }
  if (accept(c, '{')) {
    CEnum *enumeration = node_memory(c, sizeof *enumeration);
    *enumeration = (CEnum){.tag = tag};
    type->enumeration = enumeration;
    if (tag) {
      for (CEnumTag *existing = c->scope->enums; existing; existing = existing->next) {
        if (!strcmp(existing->name, tag)) {
          c99_error(c, c->line, c->file, "redefinition of enum %s", tag);
        }
      }
      CEnumTag *entry = node_memory(c, sizeof *entry);
      *entry = (CEnumTag){tag, type, c->scope->enums};
      c->scope->enums = entry;
    }
    long long value = 0;
    int negative = 0, wide = 0;
    while (!accept(c, '}')) {
      if (CURRENT_KIND(c) != C_TOK_NAME) {
        c99_error(c, c->line, c->file, "enumerator name expected");
      }
      const char *name = c->at[0]->text;
      size_t line = c->at[0]->line;
      c->at++;
      if (c->linux_c) {
        linux_attributes(c);
      }
      CType *kind = c99_int_type(C_INT);
      if (accept(c, '=')) {
        CExpr *given = constant_expression(c);
        value = const_int(c, given);
        if (c->linux_c && value > UINT32_MAX && !given->type->is_unsigned) {
          kind = c99_int_type(C_LONG);
        } else if (c->linux_c && (value < 0 || value > UINT32_MAX) &&
                   given->type->is_unsigned) {
          kind = c99_int_type(C_ULONG);
        }
      }
      if (c->linux_c && kind->kind == C_INT &&
          (value < INT32_MIN || value > INT32_MAX)) {
        kind = c99_int_type(value > 0 && value <= UINT32_MAX ? C_UINT : C_LONG);
      }
      wide |= c99_width(kind) == 8;
      negative |= value < 0 && !kind->is_unsigned;
      CVar *constant = declare(c, name, kind, 4);
      constant->enum_value = value;
      CEnumerator *member = node_memory(c, sizeof *member);
      *member = (CEnumerator){name, value, enumeration->members, line};
      enumeration->members = member;
      enumeration->count++;
      value++;
      if (!accept(c, ',')) {
        expect(c, '}', "'}' or ','");
        break;
      }
    }
    if (c->linux_c) {
      /* As in GCC: unsigned without a negative value, and as wide as its values. */
      type->is_unsigned = !negative;
      type->count = wide ? 8 : 0;
    }
  } else if (tag) {
    for (CScope *scope = c->scope; scope; scope = scope->parent) {
      for (CEnumTag *entry = scope->enums; entry; entry = entry->next) {
        if (!strcmp(entry->name, tag)) {
          return entry->type;
        }
      }
    }
    c99_error(c, c->line, c->file, "unknown enum %s", tag);
  } else {
    c99_error(c, c->line, c->file, "enum definition expected");
  }
  return type;
}

static unsigned qualifier_token(int token) {
  switch (token) {
  case C_KW_CONST:
    return C_QUAL_CONST;
  case C_KW_VOLATILE:
    return C_QUAL_VOLATILE;
  case C_KW_RESTRICT:
    return C_QUAL_RESTRICT;
  default:
    return 0;
  }
}

static CType *qualified_type(C99 *c, CType *type, unsigned qualifiers) {
  if (!type || !qualifiers) {
    return type;
  }
  CType *qualified = node_memory(c, sizeof *qualified);
  *qualified = *type;
  if (type->kind == C_ARRAY) {
    qualified->base = qualified_type(c, type->base, qualifiers);
  } else {
    qualified->qualifiers |= qualifiers;
  }
  return qualified;
}

/* Parses declaration-specifiers into a base type; NULL when absent. */
static CType *declaration_specifiers(C99 *c, int *thread_local_object) {
  int storage = 0, longs = 0, saw_complex = 0, saw_imaginary = 0;
  unsigned qualifiers = 0;
  int saw_void = 0, saw_char = 0, saw_short = 0, saw_int = 0, saw_float = 0;
  int saw_double = 0, saw_signed = 0, saw_unsigned = 0, saw_bool = 0;
  CType *from_typedef = NULL;
  CType *record_type = NULL;
  CType *enum_type = NULL;
  for (;;) {
    int k = CURRENT_KIND(c);
    if (c->linux_c) {
      CType *named = NULL;
      if (linux_specifier(c, &named, &qualifiers)) {
        from_typedef = named ? named : from_typedef;
        continue;
      }
      c->attributes.is_inline |= k == C_KW_INLINE;
      c->attributes.never_returns |= k == C_KW_NORETURN;
    }
    if (thread_local_object && k == C_TOK_NAME &&
        !strcmp(c->at[0]->text, "_Thread_local")) {
      /* A single-threaded image has one instance of each file-scope object. */
      *thread_local_object = 1;
      c->at++;
      continue;
    }
    if (k == C_TOK_NAME && attribute_start(c)) {
      declaration_hints(c);
      continue;
    }
    if (k == C_KW_COMPLEX || k == C_KW_IMAGINARY) {
      if (saw_complex || saw_imaginary) {
        c99_error(c, c->line, c->file, "conflicting floating type domains");
      }
      saw_complex = k == C_KW_COMPLEX;
      saw_imaginary = k == C_KW_IMAGINARY;
      c->at++;
      continue;
    }
    if (k == C_KW_VALUE) {
      c->uses_value_api = 1;
      from_typedef = c99_new_type(c, C_VALUE);
      c->at++;
      continue;
    }
    if (k == C_KW_TYPEDEF || k == C_KW_EXTERN || k == C_KW_STATIC || k == C_KW_AUTO ||
        k == C_KW_REGISTER) {
      storage = k;
      c->at++;
      continue;
    }
    unsigned qualifier = qualifier_token(k);
    if (qualifier || k == C_KW_INLINE || k == C_KW_NORETURN) {
      qualifiers |= qualifier;
      c->at++;
      continue;
    }
    if (k == C_KW_VOID) {
      saw_void = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_CHAR) {
      saw_char = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_SHORT) {
      saw_short = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_INT) {
      saw_int = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_LONG) {
      longs++;
      c->at++;
      continue;
    }
    if (k == C_KW_FLOAT) {
      saw_float = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_DOUBLE) {
      saw_double = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_SIGNED) {
      saw_signed = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_UNSIGNED) {
      saw_unsigned = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_BOOL) {
      saw_bool = 1;
      c->at++;
      continue;
    }
    if (k == C_KW_STRUCT || k == C_KW_UNION) {
      c->at++;
      const char *tag = NULL;
      const CAttributes outside = c->attributes;
      if (c->linux_c) {
        c->attributes = (CAttributes){0};
        linux_attributes(c);
      }
      const CAttributes before = c->attributes;
      c->attributes = outside;
      if (CURRENT_KIND(c) == C_TOK_NAME) {
        tag = c->at[0]->text;
        c->at++;
      }
      record_type = c99_new_type(c, C_RECORD);
      if (before.packed || before.align) {
        c->pending_packed = before.packed;
        c->pending_align = before.align;
      }
      record_type->record = record_specifier(c, k == C_KW_UNION, tag);
      continue;
    }
    if (k == C_KW_ENUM) {
      c->at++;
      enum_type = enum_specifier(c);
      continue;
    }
    if (k == C_TOK_NAME && !from_typedef && !record_type && !enum_type && !saw_void &&
        !saw_char && !saw_short && !saw_int && !longs && !saw_float && !saw_double &&
        !saw_signed && !saw_unsigned && !saw_bool) {
      CVar *v = lookup(c, c->at[0]->text);
      if (v && v->storage == 3) {
        from_typedef = v->type;
        c->at++;
        continue;
      }
    }
    break;
  }
  c->storage_hint = storage_of(storage);
  if ((saw_complex || saw_imaginary) &&
      ((!saw_float && !saw_double) || saw_unsigned || saw_signed)) {
    c99_error(c, c->line, c->file, "%s needs a floating type",
              saw_complex ? "_Complex" : "_Imaginary");
  }
  if (saw_int && (longs || saw_short)) {
    saw_int = 0;
  }
  /* The portable ABI represents long double with binary64. */
  int long_double =
      c->linux_c && saw_double && longs == 1 && !saw_unsigned && !saw_signed;
  if (saw_double && longs == 1 && !saw_unsigned && !saw_signed) {
    longs = 0;
  }
  int combos = (saw_void != 0) + (saw_char != 0) + (saw_short != 0) + (saw_int != 0) +
               (saw_float != 0) + (saw_double != 0) + (saw_bool != 0) +
               (from_typedef != 0) + (record_type != 0) + (enum_type != 0) +
               (longs != 0);
  if (combos > 1) {
    c99_error(c, c->line, c->file, "conflicting type specifiers");
  }
  if (longs && saw_double) {
    c99_error(c, c->line, c->file,
              "long double is not supported in the portable target");
  }
  CType *type = from_typedef ? from_typedef : record_type ? record_type : enum_type;
  if (!type) {
    int primitive;
    if (saw_void) {
      primitive = C_VOID;
    } else if (saw_bool) {
      primitive = C_BOOL;
    } else if (saw_char) {
      primitive = saw_unsigned ? C_UCHAR : saw_signed ? C_SCHAR : C_CHAR;
    } else if (saw_short) {
      primitive = saw_unsigned ? C_USHORT : C_SHORT;
    } else if (longs >= 2) {
      primitive = saw_unsigned ? C_ULLONG : C_LLONG;
    } else if (longs == 1) {
      primitive = saw_unsigned ? C_ULONG : C_LONG;
    } else if (saw_float) {
      primitive = saw_imaginary ? C_FLOAT_IMAGINARY
                  : saw_complex ? C_FLOAT_COMPLEX
                                : C_FLOAT;
    } else if (saw_double) {
      primitive = long_double     ? C_LONG_DOUBLE
                  : saw_imaginary ? C_DOUBLE_IMAGINARY
                  : saw_complex   ? C_DOUBLE_COMPLEX
                                  : C_DOUBLE;
    } else if (saw_int || saw_signed || saw_unsigned) {
      primitive = saw_unsigned ? C_UINT : C_INT;
    } else {
      return NULL;
    }
    type = c99_int_type(primitive);
  }
  return qualified_type(c, type, qualifiers);
}

static CType *parse_type_name(C99 *c) {
  return declaration_specifiers(c, NULL);
}

static int storage_of(int keyword) {
  switch (keyword) {
  case C_KW_TYPEDEF:
    return 3;
  case C_KW_EXTERN:
    return 2;
  case C_KW_STATIC:
    return 1;
  default:
    return 0;
  }
}

/* C99 still permits identifier-list definitions. Keep the order of the
 * identifiers, independent of the order of the following declarations. */
static void identifier_parameters(C99 *c, CType *fn) {
  do {
    if (CURRENT_KIND(c) != C_TOK_NAME) {
      c99_error(c, c->line, c->file, "expected parameter name");
    }
    declare(c, (*c->at++)->text, NULL, 0);
    add_param(c, fn, NULL);
  } while (accept(c, ','));
  expect(c, ')', "')' after parameter names");
  while (is_type_kind(c)) {
    CType *base = parse_type_name(c);
    c->storage_hint = 0;
    do {
      const char *name = NULL;
      CType *type = NULL;
      declarator(c, base, &name, &type);
      declaration_hints(c);
      CVar *v = name ? scope_var(c, c->scope, name) : NULL;
      if (!name || !v || v->type || !type || type->kind == C_VOID) {
        c99_error(c, c->line, c->file, "invalid parameter declaration");
      }
      if (type->kind == C_ARRAY) {
        type = pointer_to(c, type->base);
      } else if (type->kind == C_FUNCTION) {
        type = pointer_to(c, type);
      }
      v->type = type;
    } while (accept(c, ','));
    expect(c, ';', "';' after parameter declaration");
  }
  size_t i = fn->param_count;
  for (CVar *v = c->scope->vars; v; v = v->next) {
    if (v->storage != 0) {
      continue;
    }
    if (!v->type) {
      c99_error(c, c->line, c->file, "missing parameter type for %s", v->name);
    }
    fn->params[--i] = v->type;
  }
  if (CURRENT_KIND(c) != '{') {
    c99_error(c, c->line, c->file, "identifier list requires a function body");
  }
}

/* Parameter list shared by function declarators. */
static void parameter_list(C99 *c, CType *fn) {
  if (accept(c, ')')) {
    fn->unspecified = c->linux_c;
    return;
  }
  if (CURRENT_KIND(c) == C_KW_VOID && c->at[1]->kind == ')') {
    c->at += 2;
    return;
  }
  push_scope(c);
  if (CURRENT_KIND(c) == C_TOK_NAME && !is_type_kind(c)) {
    identifier_parameters(c, fn);
    return;
  }
  for (;;) {
    if (accept(c, ')')) {
      break;
    }
    if (accept(c, C_TOK_ELLIPSIS)) {
      if (!fn->param_count) {
        c99_error(c, c->line, c->file, "ellipsis requires a named parameter");
      }
      expect(c, ')', "')' after ellipsis");
      fn->variadic = 1;
      /* The named signature stays unchanged. C callers supply one additional
       * argument pointing to the promoted values in declaration order. */
      if (!c->linux_c) {
        declare(c, "__c_va_base", pointer_to(c, c99_int_type(C_UCHAR)), 0);
      }
      break;
    }
    /* Same rule as members: the parameter's own first token carries its line
     * for line annotations. Keep one annotated parameter per line. */
    size_t param_line = CURRENT_KIND(c) == C_TOK_END ? c->line : c->at[0]->line;
    const CAttributes outside = c->attributes;
    CType *param_base = parse_type_name(c);
    if (!param_base) {
      c99_error(c, c->line, c->file, "parameter type expected");
    }
    const char *param_name = NULL;
    CType *param_type = NULL;
    declarator(c, param_base, &param_name, &param_type);
    if (c->linux_c) {
      linux_attributes(c);
      c->attributes = outside;
    }
    if (!param_type) {
      c99_error(c, c->line, c->file, "parameter needs a type");
    }
    if (param_type->kind == C_ARRAY) {
      param_type = pointer_to(c, param_type->base);
    }
    if (param_type->kind == C_FUNCTION) {
      param_type = pointer_to(c, param_type);
    }
    if (param_name) {
      declare(c, param_name, param_type, 0);
    }
    add_param(c, fn, param_type);
    fn->param_lines[fn->param_count - 1] = param_line;
    if (accept(c, ',')) {
      continue;
    }
    expect(c, ')', "')' or ','");
    break;
  }
  if (CURRENT_KIND(c) != '{') {
    /* No body follows (prototype or abstract declarator): the parameter
     * scope ends here. For a definition the external-declaration caller
     * pops it after the compound statement. */
    pop_scope(c);
  }
}

/* Declarator: pointers, then direct-declarator. Fills name (NULL for abstract
 * declarators) and builds the derived type over base. */
/* Parses trailing [ ] and ( ) suffixes over base, building nesting so the
 * first suffix read becomes the outer type (C builds types from the
 * identifier outward). */
static CType *type_suffix(C99 *c, CType *base) {
  if (accept(c, '[')) {
    size_t count = 0;
    int empty = 0;
    CExpr *length = NULL;
    while (c->linux_c &&
           (CURRENT_KIND(c) == C_KW_STATIC || qualifier_token(CURRENT_KIND(c)))) {
      consume(c); /* of a parameter, which is a pointer anyway */
    }
    if (CURRENT_KIND(c) != ']') {
      CExpr *given = constant_expression(c);
      long long bound = 0;
      if (c->linux_c && c->function_name && !known_number(c, given)) {
        length = given;
      } else {
        bound = const_int(c, given);
        empty = c->linux_c && !bound;
      }
      if (length) {
        /* known when the program gets here */
      } else if (bound <= 0 && !empty) {
        c99_error(c, c->line, c->file, "array size must be positive");
      }
      if ((unsigned long long)bound > SIZE_MAX) {
        c99_error(c, c->line, c->file, "array size exceeds the portable address range");
      }
      count = (size_t)bound;
    }
    expect(c, ']', "']'");
    CType *inner = type_suffix(c, base);
    CType *array = array_of(c, inner, count);
    array->unspecified = empty; /* GNU's array without elements */
    array->length = length;
    return array;
  }
  if (accept(c, '(')) {
    CType *fn = function_type(c, base);
    parameter_list(c, fn);
    return type_suffix(c, fn);
  }
  return base;
}

/* Whether the bracket that comes next holds the parameters of a function type. */
static int inside_is_type(C99 *c) {
  c->at++;
  int found = !attribute_start(c) && is_type_kind(c);
  c->at--;
  return found;
}

static void declarator(C99 *c, CType *base, const char **name, CType **out) {
  CType *type = base;
  if (c->linux_c) {
    linux_attributes(c);
  }
  while (accept(c, '*')) {
    type = pointer_to(c, type);
    unsigned qualifier;
    while ((qualifier = qualifier_token(CURRENT_KIND(c)))) {
      type->qualifiers |= qualifier;
      c->at++;
    }
    if (c->linux_c) {
      linux_attributes(c);
    }
  }
  if (CURRENT_KIND(c) == '(' && c->linux_c && inside_is_type(c)) {
    /* An abstract function, as in a cast to int (*)(int): no name comes. */
    *out = type_suffix(c, type);
    return;
  }
  if (CURRENT_KIND(c) == '(' && !is_type_kind(c) && c->at[1]->kind != ')') {
    /* Nested declarator: suffixes after the group apply inside the inner
     * pointer/array layers. Parse the inner over a placeholder and splice
     * the outer suffix chain at the placeholder position. */
    c->at++;
    const char *inner_name = NULL;
    CType *inner = NULL;
    CType placeholder = {.kind = C_VOID};
    declarator(c, &placeholder, &inner_name, &inner);
    expect(c, ')', "')'");
    CType *suffix = type_suffix(c, type);
    CType **link = &inner;
    while (*link && *link != &placeholder) {
      link = &(*link)->base;
    }
    if (!*link) {
      c99_error(c, c->line, c->file, "internal declarator splice failure");
    }
    *link = suffix;
    *name = inner_name;
    *out = inner;
    return;
  }
  if (CURRENT_KIND(c) == C_TOK_NAME) {
    *name = c->at[0]->text;
    c->at++;
  }
  *out = type_suffix(c, type);
}

/* Expressions */

#include "linux_syntax.h"

/* The type of a member as a value. In C for Linux a bit-field narrower than an int is
 * an int, also if its type is unsigned. */
static CType *member_type(C99 *c, CMember *m) {
  if (c->linux_c && m->bit_field && m->type->kind != C_BOOL && m->bit_width < 32) {
    return c99_int_type(C_INT);
  }
  return m->type;
}

static CExpr *cast_expr(C99 *c, CExpr *e, CType *target) {
  if (e->type == target) {
    return e;
  }
  CExpr *cast = new_expr(c, CX_CAST);
  cast->type = target;
  cast->cast = target;
  cast->a = e;
  return cast;
}

static CType *decay(C99 *c, CExpr *e) {
  (void)c;
  if (e->type->kind == C_ARRAY) {
    e->type = pointer_to(c, e->type->base);
  } else if (e->type->kind == C_FUNCTION) {
    e->type = pointer_to(c, e->type);
  }
  return e->type;
}

static long long atomic_order(C99 *c) {
  expect(c, ',', "','");
  CExpr *order = constant_expression(c);
  return c99_is_integer(order->type) ? const_int(c, order) : -1;
}

static CExpr *atomic_expression(C99 *c, const char *name, const CTok *location) {
  if (!strcmp(name, "signal_fence")) {
    expect(c, '(', "'('");
    CExpr *order = constant_expression(c);
    expect(c, ')', "')'");
    long long mode = c99_is_integer(order->type) ? const_int(c, order) : -1;
    if (mode < 0 || mode > 5) {
      c99_error(c, location->line, location->file, "invalid atomic fence order");
    }
    /* No asynchronous signal handler can observe ZX linear memory. */
    return cast_expr(c, order, c99_int_type(C_VOID));
  }
  if (!strcmp(name, "always_lock_free")) {
    expect(c, '(', "'('");
    long long bytes = const_int(c, constant_expression(c));
    expect(c, ',', "','");
    CExpr *address = assignment_expression(c);
    expect(c, ')', "')'");
    if (decay(c, address)->kind != C_POINTER &&
        !(address->kind == CX_INT && !address->integer)) {
      c99_error(c, location->line, location->file, "invalid atomic lock-free address");
    }
    /* Each supported width uses typed linear memory without a lock. */
    CExpr *result = new_expr(c, CX_INT);
    result->type = c99_int_type(C_BOOL);
    result->integer = bytes == 1 || bytes == 2 || bytes == 4 || bytes == 8;
    return result;
  }

  static const struct {
    const char *name;
    int kind, op;
  } operations[] = {{"load_n", CX_ATOMIC_LOAD, 0},
                    {"store_n", CX_ATOMIC_STORE, 0},
                    {"fetch_add", CX_ATOMIC_FETCH, '+'},
                    {"fetch_sub", CX_ATOMIC_FETCH, '-'},
                    {"fetch_and", CX_ATOMIC_FETCH, '&'},
                    {"fetch_or", CX_ATOMIC_FETCH, '|'},
                    {"fetch_xor", CX_ATOMIC_FETCH, '^'},
                    {"add_fetch", CX_ATOMIC_UPDATE, '+'},
                    {"sub_fetch", CX_ATOMIC_UPDATE, '-'},
                    {"and_fetch", CX_ATOMIC_UPDATE, '&'},
                    {"or_fetch", CX_ATOMIC_UPDATE, '|'},
                    {"xor_fetch", CX_ATOMIC_UPDATE, '^'},
                    {"exchange_n", CX_ATOMIC_EXCHANGE, 0},
                    {"compare_exchange_n", CX_ATOMIC_COMPARE, 0}};

  CExpr *e = NULL;
  for (size_t i = 0; i < sizeof operations / sizeof operations[0]; i++) {
    if (!strcmp(name, operations[i].name)) {
      e = new_expr(c, operations[i].kind);
      e->op = operations[i].op;
      break;
    }
  }
  if (!e) {
    return NULL;
  }
  expect(c, '(', "'('");
  e->a = assignment_expression(c);
  CType *pointer = decay(c, e->a);
  if (pointer->kind != C_POINTER ||
      (!c99_is_integer(pointer->base) && pointer->base->kind != C_POINTER) ||
      ((e->kind == CX_ATOMIC_FETCH || e->kind == CX_ATOMIC_UPDATE) &&
       (pointer->base->kind == C_POINTER || pointer->base->kind == C_BOOL))) {
    c99_error(c, location->line, location->file, "invalid object for __atomic_%s",
              name);
  }
  CType *object = pointer->base;
  if (e->kind != CX_ATOMIC_LOAD && (object->qualifiers & C_QUAL_CONST)) {
    c99_error(c, location->line, location->file,
              "atomic update requires a writable object");
  }
  e->type = object;
  if (e->kind == CX_ATOMIC_COMPARE) {
    expect(c, ',', "','");
    e->c = assignment_expression(c);
    CType *expected = decay(c, e->c);
    /* The expected value is an ordinary writable object. Strip only the
     * atomic object's outer qualifiers, preserving any pointed-to type. */
    CType unqualified = *object;
    unqualified.qualifiers = 0;
    if (expected->kind != C_POINTER ||
        !c99_compatible_type(&unqualified, expected->base, 1)) {
      c99_error(c, location->line, location->file, "invalid atomic expected pointer");
    }
    e->type = c99_int_type(C_BOOL);
  }
  if (e->kind != CX_ATOMIC_LOAD) {
    expect(c, ',', "','");
    e->b = assignment_expression(c);
    CType *source = decay(c, e->b);
    if (object->kind == C_POINTER
            ? source->kind != C_POINTER && !(e->b->kind == CX_INT && !e->b->integer)
            : !c99_is_integer(source)) {
      c99_error(c, location->line, location->file, "invalid atomic operand");
    }
    e->b = cast_expr(c, e->b, object);
    if (e->kind == CX_ATOMIC_STORE) {
      e->type = c99_int_type(C_VOID);
    }
  }
  if (e->kind == CX_ATOMIC_COMPARE) {
    expect(c, ',', "','");
    /* A strong operation is valid for either constant weak flag. */
    const_int(c, constant_expression(c));
  }
  long long mode = atomic_order(c);
  if (e->kind == CX_ATOMIC_LOAD && mode != 0 && mode != 1 && mode != 2 && mode != 5) {
    c99_error(c, location->line, location->file, "invalid atomic load order");
  }
  if (e->kind == CX_ATOMIC_STORE && mode != 0 && mode != 3 && mode != 5) {
    c99_error(c, location->line, location->file, "invalid atomic store order");
  }
  if (mode < 0 || mode > 5) {
    c99_error(c, location->line, location->file, "invalid atomic order");
  }
  if (e->kind == CX_ATOMIC_COMPARE) {
    long long failure = atomic_order(c);
    if (failure < 0 || failure == 3 || failure == 4 || failure > mode ||
        (mode == 3 && failure != 0)) {
      c99_error(c, location->line, location->file, "invalid atomic failure order");
    }
  }
  expect(c, ')', "')'");
  return e;
}

static CExpr *primary_expression(C99 *c) {
  int k = CURRENT_KIND(c);
  if (k == '(') {
    c->at++;
    if (c->linux_c && CURRENT_KIND(c) == '{') {
      return statement_expression(c);
    }
    CExpr *e = expression(c);
    expect(c, ')', "')'");
    return e;
  }
  if (k == C_TOK_INT || k == C_TOK_CHAR) {
    const CTok *t = *c->at++;
    CExpr *e = new_expr(c, CX_INT);
    e->integer = c99_token_integer(t);
    if (c->linux_c && k == C_TOK_CHAR && t->literal_kind == C_CHAR) {
      e->integer = (unsigned long long)(signed char)e->integer; /* of a char */
    }
    e->type = c99_int_type(k == C_TOK_CHAR ? C_INT : t->literal_kind);
    return e;
  }
  if (k == C_TOK_FLOAT) {
    const CTok *t = *c->at++;
    CExpr *e = new_expr(c, CX_FLOAT);
    e->number = t->value.number;
    e->type = c99_int_type(t->literal_kind);
    return e;
  }
  if (k == C_TOK_STRING) {
    const CTok *t = *c->at++;
    CExpr *e = new_expr(c, CX_STRING);
    e->text = t->text;
    int wide = t->literal_kind == C_INT;
    size_t total = t->length;
    const CTok **first = c->at - 1;
    while (CURRENT_KIND(c) == C_TOK_STRING) {
      const CTok *more = *c->at++;
      wide |= more->literal_kind == C_INT;
      if (more->length > SIZE_MAX - total) {
        c99_error(c, more->line, more->file, "string literal too large");
      }
      total += more->length;
    }
    if (c->at != first + 1) {
      /* Every prefix would live until the frontend arena is released. Size the
       * complete sequence first, then copy each token exactly once. */
      char *joined = node_memory(c, total);
      size_t used = 0;
      for (const CTok **i = first; i != c->at; i++) {
        const CTok *part = *i;
        memcpy(joined + used, part->text, part->length);
        used += part->length;
      }
      e->text = joined;
    }
    if (wide) {
      if (total > (SIZE_MAX - 4) / 4) {
        c99_error(c, t->line, t->file, "wide string literal too large");
      }
      char *data = node_memory(c, 4 * total + 4);
      size_t written = 0;
      for (size_t at = 0; at < total;) {
        unsigned value = c99_scalar(c, e->text, total, &at);
        for (unsigned byte = 0; byte < 4; byte++) {
          data[written++] = (char)(value >> (8 * byte));
        }
      }
      e->text = data;
      total = written;
    }
    e->length = total;
    e->type =
        array_of(c, c99_int_type(wide ? C_INT : C_CHAR), total / (wide ? 4 : 1) + 1);
    return e;
  }
  if (k == C_TOK_NAME) {
    const CTok *location = *c->at++;
    const char *name = location->text;
    if (!strncmp(name, "__atomic_", 9)) {
      CExpr *atomic = atomic_expression(c, name + 9, location);
      if (atomic) {
        return atomic;
      }
    }
    if (!strncmp(name, "__builtin_", 10)) {
      const char *op = name + 10;
      int pop = !strcmp(op, "popcount") || !strcmp(op, "popcountl") ||
                !strcmp(op, "popcountll");
      if (pop || !strcmp(op, "ctz") || !strcmp(op, "ctzl") || !strcmp(op, "ctzll")) {
        expect(c, '(', "'('");
        CExpr *arg = assignment_expression(c);
        expect(c, ')', "')'");
        if (!c99_is_arithmetic(arg->type)) {
          c99_error(c, location->line, location->file, "%s requires a number", name);
        }
        CExpr *count = new_expr(c, pop ? CX_POPCOUNT : CX_CTZ);
        count->type = c99_int_type(C_INT);
        const char *suffix = op + (pop ? 8 : 3);
        CType *input = c99_int_type(!*suffix ? C_UINT : suffix[1] ? C_ULLONG : C_ULONG);
        count->a = cast_expr(c, arg, input);
        return count;
      }
    }
    if (!strcmp(name, "__builtin_bswap16") || !strcmp(name, "__builtin_bswap32") ||
        !strcmp(name, "__builtin_bswap64")) {
      expect(c, '(', "'('");
      CExpr *arg = assignment_expression(c);
      expect(c, ')', "')'");
      if (!c99_is_arithmetic(arg->type)) {
        c99_error(c, location->line, location->file, "%s requires a number", name);
      }
      CExpr *swap = new_expr(c, CX_BSWAP);
      swap->type = c99_int_type(!strcmp(name, "__builtin_bswap16")   ? C_USHORT
                                : !strcmp(name, "__builtin_bswap32") ? C_UINT
                                                                     : C_ULLONG);
      swap->a = cast_expr(c, arg, swap->type);
      return swap;
    }
    if (!strcmp(name, "__builtin_frame_address")) {
      expect(c, '(', "'('");
      CExpr *level = constant_expression(c);
      expect(c, ')', "')'");
      if (!c->function_name || !c99_is_integer(level->type) ||
          const_int(c, level) != 0) {
        c99_error(c, location->line, location->file,
                  "__builtin_frame_address requires level zero inside a function");
      }
      CExpr *frame = new_expr(c, CX_FRAME_ADDRESS);
      frame->type = pointer_to(c, c99_int_type(C_VOID));
      return frame;
    }
    if (c->linux_c && name[0] == '_') {
      CExpr *own = linux_primary(c, name, location);
      if (own) {
        return own;
      }
    }
    if (!strncmp(name, "__zxv_", 6) || !strcmp(name, "zx_service")) {
      c->uses_value_api = 1;
    }
    if (!strcmp(name, "__c_tgmath1") || !strcmp(name, "__c_tgmath2") ||
        !strcmp(name, "__c_tgmath3")) {
      /* Generic arguments are inspected without evaluation. Integer arguments
       * select double even in combination with float. Only the chosen call is
       * emitted, preserving its return type (including integer results). */
      int count = name[strlen(name) - 1] - '0';
      int single = 1, complex_arg = 0;
      expect(c, '(', "'(' before generic arguments");
      for (int i = 0; i < count; i++) {
        CType *input = assignment_expression(c)->type;
        if (!c99_is_arithmetic(input)) {
          c99_error(c, c->line, c->file, "expected arithmetic argument");
        }
        single &= input->kind == C_FLOAT || input->kind == C_FLOAT_COMPLEX ||
                  input->kind == C_FLOAT_IMAGINARY;
        complex_arg |= c99_is_nonreal(input);
        expect(c, ',', "',' after generic argument");
      }
      CExpr *calls[4];
      for (int i = 0; i < 4; i++) {
        calls[i] = assignment_expression(c);
        if (i < 3) {
          expect(c, ',', "',' between math overloads");
        }
      }
      expect(c, ')', "')' after type-generic expression");
      return calls[(complex_arg ? 2 : 0) + single];
    }
    if (!strcmp(name, "__FILE__") || (c->function_name && !strcmp(name, "__func__"))) {
      CExpr *e = new_expr(c, CX_STRING);
      const char *value = c->function_name;
      if (!strcmp(name, "__FILE__")) {
        value = location->file;
        /* Compiler headers travel with the SDK. Their physical install path
         * must not become part of a portable program's string constants. */
        const char *root = c->frontend->compiler_root;
        size_t n = strlen(root);
        const char headers[] = "/src/compiler/frontends/c99/include/";
        if (!strncmp(value, root, n) &&
            !strncmp(value + n, headers, sizeof(headers) - 1)) {
          value += n + sizeof(headers) - 1;
        }
      }
      size_t length = strlen(value);
      char *text = node_memory(c, length);
      memcpy(text, value, length);
      e->text = text;
      e->length = length;
      e->type = array_of(c, c99_int_type(C_CHAR), length + 1);
      return e;
    }
    if (!strcmp(name, "__LINE__")) {
      CExpr *e = new_expr(c, CX_INT);
      e->integer = location->line;
      e->type = c99_int_type(C_INT);
      return e;
    }
    CVar *v = lookup(c, name);
    if (!v) {
      c99_error(c, c->line, c->file, "use of undeclared identifier %s", name);
    }
    if (v->storage == 4) {
      CExpr *e = new_expr(c, CX_INT);
      e->integer = (unsigned long long)v->enum_value;
      e->type = v->type;
      return e;
    }
    if (v->storage == 3) {
      c99_error(c, c->line, c->file, "unexpected type name %s", name);
    }
    CExpr *e = new_expr(c, CX_NAME);
    e->text = name;
    e->type = v->type;
    e->cast = (CType *)v; /* variable resolution travels with the node */
    if (v->function && !strcmp(name, "main")) {
      c->separate_main = 1;
    }
    return e;
  }
  c99_error(c, c->line, c->file, "expected expression");
}

/* E and what follows it: [i], (arguments), .member, ->member, ++ and --. */
static CExpr *postfix(C99 *c, CExpr *e) {
  for (;;) {
    int k = CURRENT_KIND(c);
    if (k == '[') {
      c->at++;
      CExpr *index = expression(c);
      expect(c, ']', "']'");
      CType *left = decay(c, e);
      CType *right = decay(c, index);
      if (left->kind != C_POINTER || !c99_is_integer(right)) {
        c99_error(c, e->line, e->file, "subscript requires pointer and integer");
      }
      CExpr *subscript = new_expr(c, CX_INDEX);
      subscript->a = e;
      subscript->b = index;
      subscript->type = left->base;
      e = subscript;
      continue;
    }
    if (k == '(' &&
        ((e->type->kind == C_POINTER && e->type->base->kind == C_FUNCTION) ||
         e->type->kind == C_FUNCTION)) {
      CType *fn = e->type->kind == C_FUNCTION ? e->type : e->type->base;
      c->at++;
      CExpr *call = new_expr(c, CX_CALL);
      call->a = e;
      call->type = fn->base;
      if (c->linux_c) {
        linux_arguments(c, call, fn);
        e = call;
        continue;
      }
      CExpr **tail = &call->args;
      size_t position = 0;
      if (!accept(c, ')')) {
        for (;;) {
          CExpr *argument = assignment_expression(c);
          CType *target;
          if (position < fn->param_count) {
            target = fn->params[position];
          } else if (fn->variadic) {
            CType *actual = decay(c, argument);
            target = actual->kind == C_FLOAT ? c99_int_type(C_DOUBLE)
                                             : c99_promote(c, actual);
          } else {
            c99_error(c, argument->line, argument->file, "too many arguments");
          }
          CType *source = argument->type;
          if (target->kind == C_ARRAY || target->kind == C_FUNCTION) {
            decay(c, argument);
          } else if (target->kind == C_POINTER &&
                     (source->kind == C_FUNCTION || source->kind == C_ARRAY)) {
            /* Function and array designators decay to pointers. */
            argument->type = decay(c, argument);
          } else if (c99_is_arithmetic(target) && c99_is_arithmetic(source)) {
            argument = cast_expr(c, argument, target);
          } else if (target->kind == C_POINTER &&
                     (source->kind == C_POINTER || source->kind == C_ARRAY)) {
            /* pointer pass-through */
          } else if (target->kind == C_POINTER && argument->kind == CX_INT &&
                     argument->integer == 0) {
            argument = cast_expr(c, argument, target);
          } else if (target->kind != source->kind) {
            c99_error(c, argument->line, argument->file,
                      "incompatible argument type for parameter %zu", position + 1);
          }
          position++;
          *tail = argument;
          tail = &argument->next;
          if (accept(c, ',')) {
            continue;
          }
          expect(c, ')', "')' or ','");
          break;
        }
      }
      if (position < fn->param_count) {
        c99_error(c, call->line, call->file, "too few arguments to function");
      }
      if (e->kind == CX_NAME && c->function_name &&
          !strcmp(e->text, "__zxv_c_setjmp")) {
        c->functions->saves_context = 1;
      }
      if (e->kind == CX_NAME && !strcmp(e->text, "__zxv_arguments")) {
        if (!c->function_name) {
          c99_error(c, call->line, call->file, "zxv_arguments outside a function");
        }
        c->functions->reads_arguments = 1;
      }
      if (e->kind == CX_NAME && (!strcmp(e->text, "__zxv_json_parse_safe") ||
                                 !strcmp(e->text, "__zxv_json_stringify"))) {
        c->module->needs_javascript_json = 1;
      }
      if (e->kind == CX_NAME &&
          (!strcmp(e->text, "__zxv_import") || !strcmp(e->text, "__zxv_load"))) {
        int side_effect = !strcmp(e->text, "__zxv_load");
        CExpr *path = call->args;
        if (position != (side_effect ? 1u : 2u) || path->kind != CX_STRING ||
            memchr(path->text, 0, path->length) ||
            (!side_effect && (path->next->kind != CX_STRING ||
                              memchr(path->next->text, 0, path->next->length)))) {
          c99_error(c, call->line, call->file, "imports require string literals");
        }
        const char *name = source_text(&c->frontend->arena, path->text, path->length);
        call->import = frontend_import(c->frontend, c->module, name);
        c->module->needs_javascript_regexp |=
            !strcmp(name, "ziran/javascript/regexp.c");
      }
      e = call;
      continue;
    }
    if (k == '.') {
      c->at++;
      if (CURRENT_KIND(c) != C_TOK_NAME) {
        c99_error(c, c->line, c->file, "member name expected");
      }
      const char *member = c->at[0]->text;
      c->at++;
      if (e->type->kind != C_RECORD) {
        c99_error(c, e->line, e->file, "request for member %s in non-struct", member);
      }
      CMember *m = NULL;
      for (CMember *scan = e->type->record->fields; scan; scan = scan->next) {
        if (scan->name && !strcmp(scan->name, member)) {
          m = scan;
          break;
        }
      }
      if (!m) {
        c99_error(c, c->line, c->file, "no member named %s", member);
      }
      CExpr *access = new_expr(c, CX_MEMBER);
      access->a = e;
      access->text = member;
      access->b = (CExpr *)m;
      access->type = member_type(c, m);
      e = access;
      continue;
    }
    if (k == C_TOK_ARROW) {
      c->at++;
      if (CURRENT_KIND(c) != C_TOK_NAME) {
        c99_error(c, c->line, c->file, "member name expected");
      }
      const char *member = c->at[0]->text;
      c->at++;
      CType *pointed = decay(c, e);
      if (pointed->kind != C_POINTER || pointed->base->kind != C_RECORD) {
        c99_error(c, e->line, e->file, "-> requires a pointer to struct");
      }
      CMember *m = NULL;
      for (CMember *scan = pointed->base->record->fields; scan; scan = scan->next) {
        if (scan->name && !strcmp(scan->name, member)) {
          m = scan;
          break;
        }
      }
      if (!m) {
        c99_error(c, c->line, c->file, "no member named %s", member);
      }
      CExpr *access = new_expr(c, CX_MEMBER);
      access->op = 1;
      access->a = e;
      access->text = member;
      access->b = (CExpr *)m;
      access->type = member_type(c, m);
      e = access;
      continue;
    }
    if (k == C_TOK_INCREMENT || k == C_TOK_DECREMENT) {
      if (!c99_is_arithmetic(e->type) && e->type->kind != C_POINTER) {
        c99_error(c, e->line, e->file, "++/-- requires a scalar");
      }
      c->at++;
      CExpr *post = new_expr(c, CX_POSTFIX);
      post->op = k;
      post->a = e;
      post->type = e->type;
      e = post;
      continue;
    }
    break;
  }
  return e;
}

static CExpr *postfix_expression(C99 *c) {
  return postfix(c, primary_expression(c));
}

static CExpr *unary_expression(C99 *c) {
  int k = CURRENT_KIND(c);
  if (k == C_TOK_INCREMENT || k == C_TOK_DECREMENT) {
    c->at++;
    CExpr *operand = unary_expression(c);
    if (!c99_is_arithmetic(operand->type) && operand->type->kind != C_POINTER) {
      c99_error(c, operand->line, operand->file, "++/-- requires a scalar");
    }
    CExpr *e = new_expr(c, CX_UNARY);
    e->op = k;
    e->a = operand;
    e->type = operand->type;
    return e;
  }
  if (k == '&') {
    c->at++;
    CExpr *operand = cast_expression(c);
    if (operand->kind == CX_MEMBER && ((CMember *)operand->b)->bit_field) {
      c99_error(c, operand->line, operand->file,
                "cannot take the address of a bit-field");
    }
    if (operand->type->kind == C_FUNCTION) {
      /* Function address decays to the function pointer. */
      if (c->linux_c) {
        decay(c, operand);
      }
      return operand;
    }
    CExpr *e = new_expr(c, CX_UNARY);
    e->op = '&';
    e->a = operand;
    e->type = pointer_to(c, operand->type);
    if (operand->kind == CX_NAME) {
      /* Mark address-taken so lowering allocates addressable storage. */
      CVar *v = (CVar *)operand->cast;
      v->address_taken = 1;
    }
    return e;
  }
  if (k == '*') {
    c->at++;
    CExpr *operand = cast_expression(c);
    CType *pointed = decay(c, operand);
    if (pointed->kind != C_POINTER) {
      c99_error(c, operand->line, operand->file, "cannot dereference non-pointer");
    }
    if (pointed->base->kind == C_FUNCTION) {
      return operand;
    }
    CExpr *e = new_expr(c, CX_UNARY);
    e->op = '*';
    e->a = operand;
    e->type = pointed->base;
    return e;
  }
  if (k == '+' || k == '-' || k == '~' || k == '!') {
    c->at++;
    CExpr *operand = cast_expression(c);
    if (k != '!' && !c99_is_arithmetic(operand->type)) {
      c99_error(c, operand->line, operand->file,
                "operator requires arithmetic operand");
    }
    if (k == '~' && !c99_is_integer(operand->type)) {
      c99_error(c, operand->line, operand->file, "~ requires an integer");
    }
    CExpr *e = new_expr(c, CX_UNARY);
    e->op = k;
    e->a = operand;
    if (k == '!') {
      decay(c, operand);
      e->type = c99_int_type(C_INT);
    } else {
      e->type = c99_promote(c, operand->type);
      e->a = cast_expr(c, operand, e->type);
    }
    return e;
  }
  int alignment = k == C_TOK_NAME && !strcmp(c->at[0]->text, "_Alignof");
  if (k == C_KW_SIZEOF || alignment) {
    c->at++;
    CExpr *e = new_expr(c, CX_INT);
    e->type = c99_size_type(c);
    int type_operand = 0;
    if (CURRENT_KIND(c) == '(') {
      c->at++;
      type_operand = is_type_kind(c);
      c->at--;
    }
    if (type_operand) {
      c->at++;
      CType *base = parse_type_name(c);
      if (!base) {
        c99_error(c, c->line, c->file, "type name expected");
      }
      const char *unused = NULL;
      CType *abstract = NULL;
      declarator(c, base, &unused, &abstract);
      expect(c, ')', "')'");
      if (alignment) {
        CType *element = abstract;
        while (element->kind == C_ARRAY && element->count) {
          element = element->base;
        }
        if (unused || element->kind == C_VOID || element->kind == C_FUNCTION ||
            element->kind == C_ARRAY ||
            (element->kind == C_RECORD && !element->record->complete)) {
          c99_error(c, e->line, e->file, "_Alignof requires a complete object type");
        }
        e->integer = c99_align(abstract);
      } else {
        e->integer = (unsigned long long)c99_sizeof(c, abstract);
      }
    } else if (alignment && c->linux_c) {
      CExpr *of = unary_expression(c);
      CMember *member = of->kind == CX_MEMBER ? (CMember *)of->b : NULL;
      size_t given = member                ? member->align
                     : of->kind == CX_NAME ? ((CVar *)of->cast)->attributes.align
                                           : 0;
      size_t natural = member && member->packed ? 1 : c99_align(of->type);
      e->integer = given > natural ? given : natural;
    } else if (alignment) {
      c99_error(c, e->line, e->file, "_Alignof requires a parenthesized type name");
    } else {
      CExpr *operand = unary_expression(c);
      if (operand->kind == CX_MEMBER && ((CMember *)operand->b)->bit_field) {
        c99_error(c, operand->line, operand->file,
                  "sizeof cannot be applied to a bit-field");
      }
      e->integer = (unsigned long long)c99_sizeof(c, operand->type);
    }
    return e;
  }
  if (k == C_TOK_NAME && !strcmp(c->at[0]->text, "__c_offsetof")) {
    c->at++;
    expect(c, '(', "'('");
    CType *base = parse_type_name(c);
    const char *unused = NULL;
    CType *record = NULL;
    declarator(c, base, &unused, &record);
    expect(c, ',', "','");
    if (CURRENT_KIND(c) != C_TOK_NAME) {
      c99_error(c, c->line, c->file, "offsetof needs a member name");
    }
    const char *member = c->at[0]->text;
    c->at++;
    expect(c, ')', "')'");
    if (record->kind != C_RECORD) {
      c99_error(c, c->line, c->file, "offsetof requires a struct type");
    }
    for (CMember *m = record->record->fields; m; m = m->next) {
      if (m->name && !strcmp(m->name, member)) {
        if (m->bit_field) {
          c99_error(c, c->line, c->file, "offsetof cannot be applied to a bit-field");
        }
        CExpr *e = new_expr(c, CX_INT);
        e->integer = (unsigned long long)m->offset;
        e->type = c99_int_type(C_ULONG);
        return e;
      }
    }
    c99_error(c, c->line, c->file, "no member named %s", member);
  }
  return postfix_expression(c);
}

static CExpr *cast_expression(C99 *c) {
  /* Only a parenthesized type can start a cast or compound literal. Ordinary
   * identifiers are resolved by primary_expression in their actual scope. */
  if (CURRENT_KIND(c) != '(') {
    return unary_expression(c);
  }
  c->at++;
  int type_ahead = is_type_kind(c);
  c->at--;
  if (type_ahead) {
    const CTok **saved = c->at;
    size_t saved_line = c->line;
    const char *saved_file = c->file;
    c->at++;
    CType *base = parse_type_name(c);
    const char *unused = NULL;
    CType *target = NULL;
    declarator(c, base, &unused, &target);
    if (CURRENT_KIND(c) == ')' && target) {
      c->at++;
      if (CURRENT_KIND(c) == '{') {
        /* Compound literal: an unnamed object; lowering allocates storage. */
        CExpr *e = new_expr(c, CX_COMPOUND);
        e->cast = target;
        e->type = target;
        e->b = initializer(c, target);
        if (target->kind == C_ARRAY && !target->count) {
          CExpr *string = c99_string_initializer(target, e->b);
          target->count = string ? string->type->count : initializer_count(e->b);
          if (!target->count) {
            c99_error(c, e->line, e->file,
                      "array size cannot be determined from the initializer");
          }
        }
        return postfix(c, e);
      }
      CExpr *operand = cast_expression(c);
      CExpr *e = new_expr(c, CX_CAST);
      e->cast = target;
      e->type = target;
      if (c->linux_c) {
        if (target->kind != C_VOID) {
          linux_convert(c, operand, target);
        }
        e->a = operand;
        return e;
      }
      CType *source = operand->type;
      if (c99_is_arithmetic(target) && c99_is_arithmetic(source)) {
        e->a = operand;
        return e;
      }
      if (target->kind == C_POINTER &&
          (source->kind == C_POINTER || source->kind == C_ARRAY)) {
        e->a = operand;
        return e;
      }
      /* Explicit integer casts to data pointers use the low address word.
         This includes the all-ones error pointer returned by shmat. */
      if ((c99_is_wide_integer(target) &&
           (source->kind == C_ARRAY ||
            (source->kind == C_POINTER && source->base->kind != C_FUNCTION))) ||
          (target->kind == C_POINTER && target->base->kind != C_FUNCTION &&
           c99_is_integer(source))) {
        e->a = operand;
        return e;
      }
      if (target->kind == C_POINTER && operand->kind == CX_INT &&
          operand->integer == 0) {
        /* Null pointer constant: lowering emits the canonical {0, 0}. */
        e->a = operand;
        return e;
      }
      if (target->kind == C_BOOL && c99_is_scalar(source)) {
        e->a = operand;
        return e;
      }
      if (target->kind == C_VOID) {
        e->a = operand;
        return e;
      }
      if (target->kind == C_POINTER && source->kind == C_FUNCTION) {
        e->a = operand;
        return e;
      }
      if (target->kind == C_FUNCTION || source->kind == C_FUNCTION) {
        c99_error(
            c, e->line, e->file,
            "cannot cast between function and data pointers (documented limitation)");
      }
      c99_error(c, e->line, e->file,
                "unsupported cast: pointer-integer conversions are not part of the "
                "portable ABI yet (documented limitation)");
    }
    c->at = saved;
    c->line = saved_line;
    c->file = saved_file;
  }
  return unary_expression(c);
}

/* Unassigned punctuation and nonoperators terminate precedence climbing. */
static const unsigned char binary_precedence[C_TOK_GREATER_EQUAL + 1] = {
    ['*'] = 10,
    ['/'] = 10,
    ['%'] = 10,
    ['+'] = 9,
    ['-'] = 9,
    [C_TOK_SHIFT_LEFT] = 8,
    [C_TOK_SHIFT_RIGHT] = 8,
    ['<'] = 7,
    ['>'] = 7,
    [C_TOK_LESS_EQUAL] = 7,
    [C_TOK_GREATER_EQUAL] = 7,
    [C_TOK_EQUAL] = 6,
    [C_TOK_NOT_EQUAL] = 6,
    ['&'] = 5,
    ['^'] = 4,
    ['|'] = 3,
    [C_TOK_LOGICAL_AND] = 2,
    [C_TOK_LOGICAL_OR] = 1,
};

static CExpr *binary_expression(C99 *c, int min_precedence) {
  /* _Alignof and __c_offsetof are names in the token stream. Other
   * ordinary names and literals can go straight to the postfix parser. */
  int first = CURRENT_KIND(c);
  int primary = (first == C_TOK_NAME && c->at[0]->text[0] != '_') ||
                first == C_TOK_INT || first == C_TOK_FLOAT || first == C_TOK_STRING ||
                first == C_TOK_CHAR;
  CExpr *left = primary ? postfix_expression(c) : cast_expression(c);
  for (;;) {
    int k = CURRENT_KIND(c);
    int precedence = (unsigned)k < sizeof binary_precedence ? binary_precedence[k] : 0;
    if (!precedence || precedence < min_precedence) {
      return left;
    }
    c->at++;
    if (k == C_TOK_LOGICAL_AND || k == C_TOK_LOGICAL_OR) {
      CType *left_type = decay(c, left);
      if (!c99_is_scalar(left_type)) {
        c99_error(c, left->line, left->file, "logical operator requires scalars");
      }
      CExpr *right = binary_expression(c, precedence + 1);
      CType *right_type = decay(c, right);
      if (!c99_is_scalar(right_type)) {
        c99_error(c, right->line, right->file, "logical operator requires scalars");
      }
      CExpr *e = new_expr(c, CX_LOGICAL);
      e->op = k;
      e->a = left;
      e->b = right;
      e->type = c99_int_type(C_INT);
      left = e;
      continue;
    }
    CExpr *right = binary_expression(c, precedence + 1);
    CType *lt = left->type, *rt = right->type;
    if (lt->kind == C_ARRAY || lt->kind == C_FUNCTION) {
      lt = decay(c, left);
    }
    if (rt->kind == C_ARRAY || rt->kind == C_FUNCTION) {
      rt = decay(c, right);
    }
    CType *result = NULL;
    int compare = k == '<' || k == '>' || k == C_TOK_LESS_EQUAL ||
                  k == C_TOK_GREATER_EQUAL || k == C_TOK_EQUAL || k == C_TOK_NOT_EQUAL;
    if ((c99_is_nonreal(lt) || c99_is_nonreal(rt)) && k != '+' && k != '-' &&
        k != '*' && k != '/' && k != C_TOK_EQUAL && k != C_TOK_NOT_EQUAL) {
      c99_error(c, left->line, left->file, "invalid operator on complex values");
    }
    /* Identical integer types of at least int rank survive both promotion
     * and the usual conversions. Only comparisons change the result type. */
    if (lt == rt && (unsigned)lt->kind - C_INT <= C_ULLONG - C_INT) {
      result = compare ? c99_int_type(C_INT) : lt;
    } else if (k == C_TOK_SHIFT_LEFT || k == C_TOK_SHIFT_RIGHT) {
      if (!c99_is_integer(lt) || !c99_is_integer(rt)) {
        c99_error(c, left->line, left->file, "shift requires integers");
      }
      CType *promoted = c99_promote(c, lt);
      left = cast_expr(c, left, promoted);
      right = cast_expr(c, right, c99_promote(c, rt));
      result = promoted;
    } else if (compare) {
      if (c99_is_arithmetic(lt) && c99_is_arithmetic(rt)) {
        CType *usual = c99_usual(c, lt, rt);
        left = cast_expr(c, left, usual);
        right = cast_expr(c, right, usual);
      } else if (lt->kind == C_POINTER && rt->kind == C_POINTER) {
        /* Pointer comparison including null literals. */
      } else if (c->linux_c && lt->kind == C_POINTER && c99_is_integer(rt)) {
        right = cast_expr(c, right, lt);
      } else if (c->linux_c && rt->kind == C_POINTER && c99_is_integer(lt)) {
        left = cast_expr(c, left, rt);
      } else if (lt->kind == C_POINTER && c99_is_integer(rt) && right->kind == CX_INT &&
                 right->integer == 0) {
        right = cast_expr(c, right, lt);
      } else if (rt->kind == C_POINTER && c99_is_integer(lt) && left->kind == CX_INT &&
                 left->integer == 0) {
        left = cast_expr(c, left, rt);
      } else if (lt->kind == C_POINTER && c99_is_integer(rt)) {
        c99_error(c, left->line, left->file,
                  "pointer-integer comparison is not part of the portable ABI yet "
                  "(documented limitation)");
      } else if (rt->kind == C_POINTER && c99_is_integer(lt)) {
        c99_error(c, left->line, left->file,
                  "pointer-integer comparison is not part of the portable ABI yet "
                  "(documented limitation)");
      } else {
        c99_error(c, left->line, left->file, "invalid comparison operands");
      }
      result = c99_int_type(C_INT);
    } else {
      int additive = k == '+' || k == '-';
      if (c99_is_arithmetic(lt) && c99_is_arithmetic(rt)) {
        CType *usual = c99_usual(c, lt, rt);
        /* Annex G.5: the product or quotient of two imaginary values is
         * real. With one real operand it is imaginary. Keep the operand
         * domains until lowering so a real coefficient is not discarded. */
        if ((k == '*' || k == '/') && (c99_is_imaginary(lt) || c99_is_imaginary(rt)) &&
            !c99_is_complex(lt) && !c99_is_complex(rt)) {
          CType *part = c99_component_type(usual);
          CType *imag = c99_int_type(part->kind == C_FLOAT ? C_FLOAT_IMAGINARY
                                                           : C_DOUBLE_IMAGINARY);
          left = cast_expr(c, left, c99_is_imaginary(lt) ? imag : part);
          right = cast_expr(c, right, c99_is_imaginary(rt) ? imag : part);
          result = c99_is_imaginary(lt) && c99_is_imaginary(rt) ? part : imag;
        } else {
          left = cast_expr(c, left, usual);
          right = cast_expr(c, right, usual);
          result = usual;
        }
      } else if (additive && lt->kind == C_POINTER && c99_is_integer(rt)) {
        right = cast_expr(c, right, c99_promote(c, rt));
        result = lt;
      } else if (k == '+' && rt->kind == C_POINTER && c99_is_integer(lt)) {
        left = cast_expr(c, left, c99_promote(c, lt));
        result = rt;
      } else if (k == '-' && lt->kind == C_POINTER && rt->kind == C_POINTER) {
        if (lt->base->kind != rt->base->kind) {
          c99_error(c, left->line, left->file, "incompatible pointer subtraction");
        }
        result = c99_difference_type(c);
      } else {
        c99_error(c, left->line, left->file, "invalid operands to binary operator");
      }
    }
    CExpr *e = new_expr(c, CX_BINARY);
    e->op = k;
    e->a = left;
    e->b = right;
    e->type = result;
    left = e;
  }
}

static int constant_condition(CExpr *e);

/* An integer constant 0, alone or cast to void *. */
static int null_constant(C99 *c, CExpr *e) {
  while (e->kind == CX_CAST && e->cast->kind == C_POINTER &&
         e->cast->base->kind == C_VOID) {
    e = e->a;
  }
  return c99_is_integer(e->type) && constant_condition(e) && !const_eval(c, e);
}

static CExpr *conditional_expression(C99 *c) {
  CExpr *cond = binary_expression(c, 0);
  if (CURRENT_KIND(c) != '?') {
    return cond;
  }
  c->at++;
  int same = c->linux_c && CURRENT_KIND(c) == ':'; /* GNU's a ?: b */
  CExpr *then_branch = same ? cond : expression(c);
  expect(c, ':', "':'");
  CExpr *else_branch = conditional_expression(c);
  CType *cond_type = decay(c, cond);
  if (!c99_is_scalar(cond_type)) {
    c99_error(c, cond->line, cond->file, "?: requires a scalar condition");
  }
  CType *left = decay(c, then_branch), *right = decay(c, else_branch);
  CType *result = NULL;
  if (c99_is_arithmetic(left) && c99_is_arithmetic(right)) {
    result = c99_usual(c, left, right);
    then_branch = cast_expr(c, then_branch, result);
    else_branch = cast_expr(c, else_branch, result);
  } else if (left->kind == C_POINTER && null_constant(c, else_branch)) {
    result = left;
    else_branch = cast_expr(c, else_branch, result);
  } else if (right->kind == C_POINTER && null_constant(c, then_branch)) {
    result = right;
    then_branch = cast_expr(c, then_branch, result);
  } else if (left->kind == C_POINTER && right->kind == C_POINTER) {
    result = right->base->kind == C_VOID ? right : left;
  } else if (left->kind == C_POINTER && right->kind == C_ARRAY) {
    result = left;
  } else if (left->kind == C_ARRAY && right->kind == C_POINTER) {
    result = right;
  } else if (left->kind == C_RECORD && right->kind == C_RECORD &&
             left->record == right->record) {
    result = left;
  } else if (left->kind == C_VALUE && right->kind == C_VALUE) {
    result = left;
  } else if (left->kind == C_VOID && right->kind == C_VOID) {
    result = c99_int_type(C_VOID);
  } else if (c->linux_c && (left->kind == C_VOID || right->kind == C_VOID)) {
    result = c99_int_type(C_VOID);
  } else if (left->kind == C_VECTOR && right->kind == C_VECTOR) {
    result = left;
  } else {
    c99_error(c, then_branch->line, then_branch->file, "incompatible ?: branches");
  }
  CExpr *e = new_expr(c, CX_CONDITIONAL);
  e->op = same;
  e->a = cond;
  e->b = then_branch;
  e->c = else_branch;
  e->type = result;
  if (constant_condition(cond)) {
    e->integer = const_eval(c, cond) ? 1 : 2; /* the only arm that runs */
  }
  return e;
}

static void need_place(C99 *c, const CExpr *e) {
  if (e->kind != CX_NAME && e->kind != CX_INDEX && e->kind != CX_MEMBER &&
      (e->kind != CX_UNARY || e->op != '*')) {
    c99_error(c, e->line, e->file, "expression is not assignable");
  }
  if (e->type->kind == C_ARRAY) {
    c99_error(c, e->line, e->file, "cannot assign to an array");
  }
}

/* LEFT = RIGHT */
static CExpr *assign(C99 *c, CExpr *left, CExpr *right) {
  need_place(c, left);
  CType *target = left->type, *source = decay(c, right);
  if (c->linux_c) {
    right = linux_convert(c, right, target);
  } else if (target->kind == C_VALUE && source->kind == C_VALUE) {
    /* Opaque ZX values preserve their runtime representation. */
  } else if (target->kind == C_RECORD && source->kind == C_RECORD &&
             target->record == source->record) {
    /* Compatible aggregate assignment copies the record's stored value. */
  } else if (c99_is_arithmetic(target) && c99_is_arithmetic(source)) {
    right = cast_expr(c, right, target);
  } else if (target->kind == C_POINTER && source->kind == C_POINTER) {
    /* pointer assignment */
  } else if (target->kind == C_POINTER && source->kind == C_ARRAY) {
    /* decayed already */
  } else if (target->kind == C_POINTER && right->kind == CX_INT &&
             right->integer == 0) {
    /* Null pointer constant assignment. */
    right = cast_expr(c, right, target);
  } else if (target->kind == C_BOOL && c99_is_scalar(source)) {
    right = cast_expr(c, right, target);
  } else {
    c99_error(c, left->line, left->file, "incompatible assignment types");
  }
  CExpr *e = new_expr(c, CX_ASSIGN);
  e->op = '=';
  e->a = left;
  e->b = right;
  e->type = target;
  return e;
}

static CExpr *assignment_expression(C99 *c) {
  CExpr *left = conditional_expression(c);
  int k = CURRENT_KIND(c);
  int compound = 0;
  int op = 0;
  switch (k) {
  case '=':
    break;
  case C_TOK_PLUS_ASSIGN:
    op = '+';
    compound = 1;
    break;
  case C_TOK_MINUS_ASSIGN:
    op = '-';
    compound = 1;
    break;
  case C_TOK_STAR_ASSIGN:
    op = '*';
    compound = 1;
    break;
  case C_TOK_SLASH_ASSIGN:
    op = '/';
    compound = 1;
    break;
  case C_TOK_PERCENT_ASSIGN:
    op = '%';
    compound = 1;
    break;
  case C_TOK_AND_ASSIGN:
    op = '&';
    compound = 1;
    break;
  case C_TOK_OR_ASSIGN:
    op = '|';
    compound = 1;
    break;
  case C_TOK_XOR_ASSIGN:
    op = '^';
    compound = 1;
    break;
  case C_TOK_SHIFT_LEFT_ASSIGN:
    op = C_TOK_SHIFT_LEFT;
    compound = 1;
    break;
  case C_TOK_SHIFT_RIGHT_ASSIGN:
    op = C_TOK_SHIFT_RIGHT;
    compound = 1;
    break;
  default:
    return left;
  }
  c->at++;
  CExpr *right = assignment_expression(c);
  if (!compound) {
    return assign(c, left, right);
  }
  need_place(c, left);
  CType *lt = left->type;
  CType *rt = right->type;
  if (op == C_TOK_SHIFT_LEFT || op == C_TOK_SHIFT_RIGHT) {
    if (!c99_is_integer(lt) || !c99_is_integer(rt)) {
      c99_error(c, left->line, left->file, "shift requires integers");
    }
    right = cast_expr(c, right, c99_promote(c, rt));
  } else if (c99_is_arithmetic(lt) && c99_is_arithmetic(rt)) {
    CType *usual = c99_usual(c, lt, rt);
    right = cast_expr(c, right, usual);
  } else if ((op == '+' || op == '-') && lt->kind == C_POINTER && c99_is_integer(rt)) {
    right = cast_expr(c, right, c99_promote(c, rt));
  } else {
    c99_error(c, left->line, left->file, "invalid compound assignment operands");
  }
  CExpr *e = new_expr(c, CX_ASSIGN);
  e->op = op;
  e->a = left;
  e->b = right;
  e->type = lt;
  return e;
}

static CExpr *expression(C99 *c) {
  CExpr *e = assignment_expression(c);
  while (CURRENT_KIND(c) == ',') {
    c->at++;
    CExpr *right = assignment_expression(c);
    CExpr *comma = new_expr(c, CX_COMMA);
    comma->a = e;
    comma->b = right;
    comma->type = right->type;
    e = comma;
  }
  return e;
}

static CExpr *constant_expression(C99 *c) {
  return conditional_expression(c);
}

/* A chained designator creates implicit sublists. Positional items continue
 * in the innermost unfinished aggregate, while a new designator always
 * starts at the nearest explicit opening brace. */
static CExpr *initializer_list(C99 *c, CType *type, int implicit) {
  CExpr *list = new_expr(c, CX_INITIALIZER);
  CExpr **tail = &list->args;
  CMember *cursor = type->kind == C_RECORD ? type->record->members : NULL;
  size_t position = 0;
  for (;;) {
    CExpr *item = NULL;
    CType *child = type;
    if (accept(c, '.')) {
      if (CURRENT_KIND(c) != C_TOK_NAME) {
        c99_error(c, c->line, c->file, "designator member expected");
      }
      if (type->kind != C_RECORD) {
        c99_error(c, c->line, c->file, "member designator requires a struct");
      }
      item = new_expr(c, CX_DESIGNATED);
      item->text = (*c->at++)->text;
      cursor = type->record->fields;
      while (cursor && (!cursor->name || strcmp(cursor->name, item->text))) {
        cursor = cursor->next;
      }
      if (!cursor) {
        c99_error(c, c->line, c->file, "no member named %s", item->text);
      }
    } else if (accept(c, '[')) {
      if (type->kind != C_ARRAY) {
        c99_error(c, c->line, c->file, "array designator requires an array");
      }
      item = new_expr(c, CX_DESIGNATED);
      long long index = const_int(c, constant_expression(c));
      if (index < 0) {
        c99_error(c, c->line, c->file, "array designator cannot be negative");
      }
      if ((unsigned long long)index >= SIZE_MAX) {
        c99_error(c, c->line, c->file, "array designator exceeds the address range");
      }
      position = (size_t)index;
      item->integer = position;
      expect(c, ']', "']'");
    }
    if (type->kind == C_ARRAY) {
      child = type->base;
      position++;
    } else if (type->kind == C_RECORD) {
      while (cursor && !cursor->name && cursor->bit_field) {
        cursor = cursor->next;
      }
      if (!cursor) {
        c99_error(c, c->line, c->file, "too many initializers");
      }
      child = cursor->type;
      cursor = type->record->is_union ? NULL : cursor->next;
      while (cursor && !cursor->name && cursor->bit_field) {
        cursor = cursor->next;
      }
    }
    if (!item) {
      item = initializer(c, child);
    } else if (CURRENT_KIND(c) == '.' || CURRENT_KIND(c) == '[') {
      item->c = initializer_list(c, child, 1);
    } else {
      expect(c, '=', "'='");
      item->c = initializer(c, child);
    }
    *tail = item;
    tail = &item->next;
    if (implicit) {
      if (CURRENT_KIND(c) != ',' || c->at[1]->kind == '}' || c->at[1]->kind == '.' ||
          c->at[1]->kind == '[' ||
          (type->kind == C_ARRAY ? position >= type->count : !cursor)) {
        break;
      }
      c->at++;
    } else if (!accept(c, ',')) {
      expect(c, '}', "'}' or ','");
      break;
    } else if (accept(c, '}')) {
      break;
    }
  }
  return list;
}

static CExpr *initializer(C99 *c, CType *type) {
  if (c->linux_c) {
    return linux_initializer(c, type);
  }
  if (!accept(c, '{')) {
    return assignment_expression(c);
  }
  if (accept(c, '}')) {
    return new_expr(c, CX_INITIALIZER);
  }
  if (type && c99_is_scalar(type)) {
    /* A scalar may have braces around its one value. */
    CExpr *value = assignment_expression(c);
    accept(c, ',');
    expect(c, '}', "'}'");
    return value;
  }
  return initializer_list(c, type, 0);
}

/* A designator can move the next position in either direction. */
static size_t initializer_count(CExpr *init) {
  if (init->kind != CX_INITIALIZER) {
    return 0;
  }
  size_t count = 0, position = 0;
  for (CExpr *item = init->args; item; item = item->next) {
    if (item->kind == CX_DESIGNATED && !item->text) {
      position = (size_t)item->integer;
    }
    if (++position > count) {
      count = position;
    }
  }
  return count;
}

/* Statements */

static CStmt *compound_statement(C99 *c);

/* Only evaluate integer expressions which cannot read storage, call out or
 * trap. The usual promotions and casts are already present in the tree. */
static int constant_condition(CExpr *e) {
  if (!c99_is_integer(e->type)) {
    return 0;
  }
  switch (e->kind) {
  case CX_INT:
    return 1;
  case CX_POPCOUNT:
  case CX_BSWAP:
  case CX_CAST:
    return constant_condition(e->a);
  case CX_UNARY:
    return (e->op == '+' || e->op == '-' || e->op == '~' || e->op == '!') &&
           constant_condition(e->a);
  case CX_BINARY:
    if (e->op == '/' || e->op == '%' || e->op == C_TOK_SHIFT_LEFT ||
        e->op == C_TOK_SHIFT_RIGHT) {
      return 0;
    }
    return constant_condition(e->a) && constant_condition(e->b);
  case CX_LOGICAL:
    return constant_condition(e->a) && constant_condition(e->b);
  default:
    return 0;
  }
}

/* A goto or switch can enter an otherwise dead arm. Keep control transfers
 * as well, so the normal label and loop diagnostics still see them. */
static int has_control_transfer(CStmt *s) {
  if (!s) {
    return 0;
  }
  switch (s->kind) {
  case CS_LABEL:
  case CS_CASE:
  case CS_DEFAULT:
  case CS_GOTO:
  case CS_BREAK:
  case CS_CONTINUE:
    return 1;
  case CS_BLOCK:
    for (CStmt *item = s->list; item; item = item->next) {
      if (has_control_transfer(item)) {
        return 1;
      }
    }
    return 0;
  default:
    return has_control_transfer(s->body) || has_control_transfer(s->else_body);
  }
}

static CStmt *statement(C99 *c) {
  begin_statement(c);
  if (c->linux_c && attribute_statement(c)) {
    linux_attributes(c);
  }
  int k = CURRENT_KIND(c);
  if (c->linux_c && name_is(c, "__asm__")) {
    return assembler_statement(c);
  }
  if (k == '{') {
    return compound_statement(c);
  }
  if (k == C_KW_IF) {
    c->at++;
    expect(c, '(', "'('");
    CStmt *s = new_stmt(c, CS_IF);
    s->expr = expression(c);
    decay(c, s->expr);
    if (!c99_is_scalar(s->expr->type)) {
      c99_error(c, s->expr->line, s->file, "if requires a scalar condition");
    }
    expect(c, ')', "')'");
    s->body = statement(c);
    if (accept(c, C_KW_ELSE)) {
      s->else_body = statement(c);
    }
    /* Parse and type-check both arms before pruning. Module declarations
     * must remain direct statements in the original initializer. */
    if (c->function_name && strcmp(c->function_name, "zx_module_init") &&
        constant_condition(s->expr)) {
      int taken = const_eval(c, s->expr) != 0;
      if (!has_control_transfer(taken ? s->else_body : s->body)) {
        CStmt *selected = taken ? s->body : s->else_body;
        return selected ? selected : new_stmt(c, CS_EMPTY);
      }
    }
    return s;
  }
  if (k == C_KW_WHILE) {
    c->at++;
    expect(c, '(', "'('");
    CStmt *s = new_stmt(c, CS_WHILE);
    s->expr = expression(c);
    decay(c, s->expr);
    if (!c99_is_scalar(s->expr->type)) {
      c99_error(c, s->expr->line, s->file, "while requires a scalar condition");
    }
    expect(c, ')', "')'");
    s->body = statement(c);
    return s;
  }
  if (k == C_KW_DO) {
    c->at++;
    CStmt *s = new_stmt(c, CS_DO);
    s->body = statement(c);
    expect(c, C_KW_WHILE, "while");
    expect(c, '(', "'('");
    s->expr = expression(c);
    decay(c, s->expr);
    if (!c99_is_scalar(s->expr->type)) {
      c99_error(c, s->expr->line, s->file, "do/while requires a scalar condition");
    }
    expect(c, ')', "')'");
    expect(c, ';', "';'");
    return s;
  }
  if (k == C_KW_FOR) {
    c->at++;
    expect(c, '(', "'('");
    CStmt *s = new_stmt(c, CS_FOR);
    push_scope(c);
    if (CURRENT_KIND(c) != ';') {
      CStmt *init;
      if (is_type_kind(c)) {
        init = new_stmt(c, CS_DECL);
        declaration(c, init);
      } else {
        init = new_stmt(c, CS_EXPR);
        init->expr = expression(c);
        expect(c, ';', "';'");
      }
      s->list = init;
    } else {
      c->at++;
    }
    if (CURRENT_KIND(c) != ';') {
      s->expr = expression(c);
      decay(c, s->expr);
      if (s->expr && !c99_is_scalar(s->expr->type)) {
        c99_error(c, s->expr->line, s->file, "for requires a scalar condition");
      }
    }
    expect(c, ';', "';'");
    if (CURRENT_KIND(c) != ')') {
      s->else_body = new_stmt(c, CS_EXPR);
      s->else_body->expr = expression(c);
    }
    expect(c, ')', "')'");
    s->body = statement(c);
    pop_scope(c);
    return s;
  }
  if (k == C_KW_SWITCH) {
    c->at++;
    expect(c, '(', "'('");
    CStmt *s = new_stmt(c, CS_SWITCH);
    s->expr = expression(c);
    if (!c99_is_integer(s->expr->type)) {
      c99_error(c, s->expr->line, s->file, "switch requires an integer");
    }
    s->expr = cast_expr(c, s->expr, c99_promote(c, s->expr->type));
    expect(c, ')', "')'");
    s->body = statement(c);
    return s;
  }
  if (k == C_KW_CASE) {
    c->at++;
    CStmt *s = new_stmt(c, CS_CASE);
    CExpr *value = constant_expression(c);
    s->case_value = const_eval(c, value);
    if (c->linux_c && accept(c, C_TOK_ELLIPSIS)) {
      s->expr = constant_expression(c); /* the last value of a range */
      s->last_value = const_eval(c, s->expr);
    }
    expect(c, ':', "':'");
    return s;
  }
  if (k == C_KW_DEFAULT) {
    c->at++;
    expect(c, ':', "':'");
    return new_stmt(c, CS_DEFAULT);
  }
  if (k == C_KW_BREAK) {
    c->at++;
    expect(c, ';', "';'");
    return new_stmt(c, CS_BREAK);
  }
  if (k == C_KW_CONTINUE) {
    c->at++;
    expect(c, ';', "';'");
    return new_stmt(c, CS_CONTINUE);
  }
  if (k == C_KW_RETURN) {
    c->at++;
    CStmt *s = new_stmt(c, CS_RETURN);
    if (CURRENT_KIND(c) != ';') {
      s->expr = expression(c);
      c->returns_status |= s->expr->kind != CX_INT || s->expr->integer;
    }
    expect(c, ';', "';'");
    return s;
  }
  if (k == C_KW_GOTO) {
    c->at++;
    if (CURRENT_KIND(c) != C_TOK_NAME) {
      c99_error(c, c->line, c->file, "label name expected");
    }
    CStmt *s = new_stmt(c, CS_GOTO);
    s->text = c->at[0]->text;
    c->at++;
    expect(c, ';', "';'");
    return s;
  }
  if (k == C_TOK_NAME && c->at[1]->kind == ':') {
    CStmt *s = new_stmt(c, CS_LABEL);
    s->text = c->at[0]->text;
    c->at += 2;
    if (c->linux_c) {
      linux_attributes(c);
    }
    return s;
  }
  if (k == ';') {
    c->at++;
    return new_stmt(c, CS_EMPTY);
  }
  CStmt *s = new_stmt(c, CS_EXPR);
  s->expr = expression(c);
  expect(c, ';', "';'");
  return s;
}

static CStmt *compound_statement(C99 *c) {
  expect(c, '{', "'{'");
  CStmt *block = new_stmt(c, CS_BLOCK);
  CStmt **tail = &block->list;
  push_scope(c);
  while (CURRENT_KIND(c) != '}' && CURRENT_KIND(c) != C_TOK_END) {
    if (static_assertion(c)) {
      continue;
    }
    if (is_type_kind(c) && !(c->linux_c && attribute_statement(c))) {
      /* Type keyword, storage class or typedef name: a declaration. */
      begin_statement(c);
      CStmt *decl = new_stmt(c, CS_DECL);
      declaration(c, decl);
      if (decl->list) {
        *tail = decl;
        tail = &decl->next;
      }
      continue;
    }
    *tail = statement(c);
    tail = &(*tail)->next;
  }
  pop_scope(c);
  expect(c, '}', "'}'");
  return block;
}

/* Declarations. Appends CVar nodes to the block statement list. */
static void declaration(C99 *c, CStmt *block) {
  size_t line = c->line;
  const char *file = c->file;
  c->attributes = (CAttributes){0};
  CType *base = parse_type_name(c);
  if (!base) {
    c99_error(c, line, file, "type name expected in declaration");
  }
  const CAttributes specified = c->attributes;
  /* parse_type_name consumed the storage class and recorded it. */
  int storage = c->storage_hint;
  c->storage_hint = 0;
  if (accept(c, ';')) {
    return; /* bare struct/enum definition */
  }
  for (;;) {
    const char *name = NULL;
    CType *type = NULL;
    c->attributes = specified;
    declarator(c, base, &name, &type);
    declaration_hints(c);
    if (c->linux_c && type && (storage == 3 || c->attributes.vector_bytes)) {
      type = attributed_type(c, type);
    }
    const CAttributes attributes = c->attributes;
    if (c->linux_c && storage == 0 && type && type->kind == C_FUNCTION) {
      storage = 2; /* a function that is declared in a block */
    }
    if (!type) {
      c99_error(c, line, file, "declarator expected");
    }
    if (!name) {
      c99_error(c, line, file, "declaration name expected");
    }
    CVar *visible = storage == 2 ? lookup(c, name) : NULL;
    if (c->linux_c && storage == 2) {
      CVar *here = scope_var(c, c->scope, name);
      if (here && here->storage == 2) {
        goto next; /* declared again in the same block */
      }
    }
    CVar *var = declare(c, name, type, storage);
    var->attributes = attributes;
    var->line = c->linux_c ? line : var->line;
    var->unit = c->linux_c ? c : var->unit;
    var->is_global = c->scope->parent == NULL;
    if (visible && visible->is_global) {
      if (!c99_compatible_type(visible->type, type, 1) || CURRENT_KIND(c) == '=') {
        c99_error(c, line, file, "incompatible extern declaration of '%s'", name);
      }
      var->is_global = 1;
      var->definition = visible->definition ? visible->definition : visible;
      /* Keep a file-local object referenced by a block extern addressable. */
      if (var->definition->storage == 1) {
        var->definition->address_taken = 1;
      }
      var->function = visible->function;
    }
    if (accept(c, '=')) {
      var->init = initializer(c, type);
      if (type->kind == C_ARRAY && type->count == 0) {
        /* Incomplete array declarator: the element count comes from the
         * brace list, or from a char-array string literal plus terminator. */
        CExpr *string = c99_string_initializer(type, var->init);
        type->count = string ? string->type->count : initializer_count(var->init);
        if (!type->count) {
          c99_error(c, line, file,
                    "array size cannot be determined from the initializer");
        }
      }
      if (var->init->kind == CX_INITIALIZER && c99_is_scalar(type)) {
        c99_error(c, line, file, "scalar initialized with a brace list");
      }
      if (var->init->kind != CX_INITIALIZER && type->kind != C_ARRAY &&
          type->kind != C_RECORD && !c->linux_c) {
        if (type->kind == C_VALUE && var->init->type->kind == C_VALUE) {
          /* Opaque ZX value initializer. */
        } else if (c99_is_arithmetic(type) && c99_is_arithmetic(var->init->type)) {
          var->init = cast_expr(c, var->init, type);
        } else if (type->kind == C_BOOL && c99_is_scalar(var->init->type)) {
          var->init = cast_expr(c, var->init, type);
        } else if (type->kind == C_POINTER && (var->init->type->kind == C_POINTER ||
                                               var->init->type->kind == C_ARRAY ||
                                               (type->base->kind == C_FUNCTION &&
                                                var->init->type->kind == C_FUNCTION))) {
          /* pointer initializer */
        } else if (type->kind == C_POINTER && var->init->kind == CX_INT &&
                   var->init->integer == 0) {
          var->init = cast_expr(c, var->init, type);
        } else if (type->kind == C_RECORD || type->kind == C_ARRAY) {
          /* aggregate copy */
        } else {
          c99_error(c, line, file, "incompatible initializer");
        }
      }
    }
    if (storage == 3) {
      /* typedef: no initializer allowed, no runtime object. Keep the
         declaring line and unit so the declared-type pass can tell the
         module's own typedefs from an included unit's. */
      var->storage = 3;
      var->line = line;
      var->file = file;
    }
    CStmt *entry = new_stmt(c, CS_DECL);
    entry->expr = (CExpr *)var;
    entry->list = block->list;
    if (!block->list) {
      block->list = entry;
    } else {
      CStmt *last = block->list;
      while (last->next) {
        last = last->next;
      }
      last->next = entry;
    }
  next:
    if (accept(c, ',')) {
      continue;
    }
    expect(c, ';', "';'");
    break;
  }
}

/* Translation unit */

/* The declarator retains a parameter scope only for a function body. */
static void function_definition(C99 *c, CScope *file_scope, CVar *var, CType *type,
                                size_t line, const char *file) {
  if (var->defined) {
    c99_error(c, line, file, "redefinition of %s", var->name);
  }
  var->defined = 1;
  CFn *fn = node_memory(c, sizeof *fn);
  *fn = (CFn){.name = var->name,
              .type = type,
              .line = line,
              .file = file,
              .slot = -1,
              .defined = 1,
              .is_static = var->storage == 1,
              .next = c->functions};
  c->functions = fn;
  var->function = fn;
  c->function_name = fn->name;
  c->returns_status = 0;
  fn->body = compound_statement(c);
  if (c->returns_status && !strcmp(fn->name, "main")) {
    c->separate_main = 1;
  }
  c->function_name = NULL;
  if (c->scope != file_scope) {
    CVar *reversed = NULL;
    for (CVar *v = c->scope->vars; v;) {
      CVar *next = v->next;
      if (v->storage == 0) {
        v->next = reversed;
        reversed = v;
      }
      v = next;
    }
    fn->params = reversed;
    pop_scope(c);
  }
}

static void object_declaration(C99 *c, CVar *var, CType *type, int storage, size_t line,
                               const char *file) {
  if (type->kind == C_VOID) {
    c99_error(c, line, file, "object '%s' has type void", var->name);
  }
  if (accept(c, '=')) {
    if (var->defined) {
      c99_error(c, line, file, "redefinition of %s", var->name);
    }
    var->defined = 1;
    var->init = initializer(c, type);
    if (type->kind == C_ARRAY && !type->count) {
      CExpr *string = c99_string_initializer(type, var->init);
      if (var->type->count) {
        type->count = var->type->count;
      } else {
        type->count = string ? string->type->count : initializer_count(var->init);
      }
      if (!type->count) {
        c99_error(c, line, file,
                  "array size cannot be determined from the initializer");
      }
    }
  } else if (storage != 2) {
    var->tentative = 1;
  }
  if (var->type->kind == C_ARRAY) {
    if (var->type->count && type->count && var->type->count != type->count) {
      c99_error(c, line, file, "incompatible declarations of '%s'", var->name);
    }
    if (!var->type->count) {
      var->type->count = type->count;
    }
  }
}

static CVar *file_declare(C99 *c, CScope *scope, const char *name, CType *type,
                          int storage, size_t line, const char *file) {
  CVar *var = scope_var(c, scope, name);
  if (var) {
    if (var->storage >= 3 ||
        (type->kind == C_FUNCTION ? var->type->kind != C_FUNCTION ||
                                        var->type->base->kind != type->base->kind
                                  : !c99_compatible_type(var->type, type, 1))) {
      c99_error(c, line, file, "incompatible declarations of '%s'", name);
    }
    if ((storage == 1 && var->storage != 1) ||
        (storage == 0 && var->storage == 1 && type->kind != C_FUNCTION)) {
      c99_error(c, line, file, "conflicting linkage for '%s'", name);
    }
    return var;
  }
  var = insert_var(c, scope, name, type, storage == 1 ? 1 : 2);
  var->is_global = 1;
  var->unit = c;
  var->line = line;
  var->file = file;
  return var;
}

static void external_declaration(C99 *c) {
  if (static_assertion(c)) {
    return;
  }
  size_t line = c->at[0]->line;
  const char *file = c->at[0]->file;
  CScope *scope = c->scope;
  int thread_local_object = 0;
  if (c->linux_c && accept(c, ';')) {
    return;
  }
  c->attributes = (CAttributes){0};
  CType *base = declaration_specifiers(c, &thread_local_object);
  const CAttributes specified = c->attributes;
  if (!base) {
    c99_error(c, line, file, "type name expected at file scope");
  }
  int storage = c->storage_hint;
  int specified_extern = storage == 2;
  c->storage_hint = 0;
  if (accept(c, ';')) {
    return;
  }
  do {
    const char *name = NULL;
    CType *type = NULL;
    c->attributes = specified;
    declarator(c, base, &name, &type);
    declaration_hints(c);
    if (c->linux_c && type && (storage == 3 || c->attributes.vector_bytes)) {
      type = attributed_type(c, type);
    }
    const CAttributes attributes = c->attributes;
    if (!name) {
      c99_error(c, line, file, "declaration name expected");
    }
    if (thread_local_object && (storage == 3 || type->kind == C_FUNCTION)) {
      c99_error(c, line, file, "_Thread_local requires an object");
    }
    if (storage == 3) {
      /* typedef: no initializer and no runtime object. Keep the declaring
         line and unit so the declared-type pass can tell the module's own
         typedefs from an included unit's. */
      CVar *known = c->linux_c ? scope_var(c, scope, name) : NULL;
      if (known && known->storage == 3 && c99_compatible_type(known->type, type, 1)) {
        continue;
      }
      CVar *var = declare_in(c, scope, name, type, storage);
      var->line = line;
      var->file = file;
      continue;
    }
    if (type->kind == C_ARRAY && !type->count && type == base) {
      /* Completing a declaration through an incomplete array typedef does
       * not change the typedef or other objects declared with it. */
      type = node_memory(c, sizeof *type);
      *type = *base;
    }
    CVar *var = file_declare(c, scope, name, type, storage, line, file);
    if (c->linux_c) {
      int plain = !attributes.is_inline || specified_extern;
      join_attributes(&var->attributes, &attributes);
      var->external |= type->kind == C_FUNCTION && plain;
      if (type->kind == C_FUNCTION && !type->unspecified) {
        var->type = type; /* its parameters are known now */
      }
    }
    if (type->kind == C_FUNCTION) {
      if (CURRENT_KIND(c) == '{') {
        /* A definition supplies the parameters omitted by an earlier f(). */
        var->type = type;
        function_definition(c, scope, var, type, line, file);
        return;
      }
    } else {
      object_declaration(c, var, type, storage, line, file);
    }
  } while (accept(c, ','));
  expect(c, ';', "';'");
}

/* The compiler calls this before lexing to reset per-module state. */
void c99_frontend(C99 *c) {
  c->scope = NULL;
  c->file_scope = NULL;
  c->functions = NULL;
  c->at = NULL;
  c->count = 0;
  c->capacity_tokens = 0;
  c->tokens = NULL;
  c->storage_hint = 0;
  c->next_expr = NULL;
  c->next_stmt = NULL;
  c->next_var = NULL;
  c->next_scope = NULL;
  c->expr_left = c->stmt_left = c->var_left = c->scope_left = 0;
  c->line = 1;
  c->file = NULL;
  c->return_slot = NULL;
  c->annotations = NULL;
  c->declared_public = 0;
  c->uses_value_api = 0;
}

/* Keep main callable with its original C signature. The zero-parameter ZX
 * entry owns startup and termination, including the final exit status. */
static void adapt_main(C99 *c) {
  CVar *var = lookup(c, "main");
  if (!var || !var->function || var->storage == 1) {
    return;
  }
  CType *type = var->type;
  int plain = c->separate_main && !type->param_count;
  if (type->variadic || type->base->kind != C_INT ||
      (!plain && (type->param_count != 2 || type->params[0]->kind != C_INT ||
                  type->params[1]->kind != C_POINTER ||
                  type->params[1]->base->kind != C_POINTER ||
                  type->params[1]->base->base->kind != C_CHAR))) {
    return;
  }
  var->function->is_static = 1;
  var->function->name = "__c_main";
  if (!plain) {
    c99_main_arguments(c);
    while (CURRENT_KIND(c) != C_TOK_END) {
      external_declaration(c);
    }
    CVar *start = lookup(c, "__c_start_main");
    if (!start || !start->function || !start->function->defined) {
      c99_error(c, var->line, var->file, "missing C argument entry");
    }
    CFn *entry = start->function;
    entry->name = "main";
    entry->is_static = 0;
    return;
  }
  CExpr *callee = new_expr(c, CX_NAME);
  callee->text = var->name;
  callee->type = type;
  callee->cast = (CType *)var;
  CExpr *call = new_expr(c, CX_CALL);
  call->a = callee;
  call->type = type->base;
  CStmt *body = new_stmt(c, CS_RETURN);
  body->expr = call;
  CFn *entry = node_memory(c, sizeof *entry);
  *entry = (CFn){.name = "main",
                 .type = function_type(c, type->base),
                 .line = var->line,
                 .file = var->file,
                 .slot = -1,
                 .defined = 1,
                 .body = body,
                 .next = c->functions};
  c->functions = entry;
}

/* Only direct statements in the initializer declare exports. This keeps names
 * and slots static even when the value is a closure or a mutable object. */
static const char *binding_literal(C99 *c, CExpr *arg) {
  if (arg->kind != CX_STRING || !arg->length || memchr(arg->text, 0, arg->length)) {
    c99_error(c, arg->line, arg->file, "expected a non-empty string literal");
  }
  return source_text(&c->frontend->arena, arg->text, arg->length);
}

static void module_bindings(C99 *c, CFn *fn) {
  if (!fn->is_static || fn->type->base->kind != C_VOID || fn->type->param_count ||
      fn->type->variadic) {
    c99_error(c, fn->line, fn->file, "expected static void zx_module_init(void)");
  }
  c->initializer = fn;
  CExport **next = &c->exports;
  for (CStmt *s = fn->body->list; s; s = s->next) {
    CExpr *call = s->expr;
    if (s->kind != CS_EXPR || !call || call->kind != CX_CALL ||
        call->a->kind != CX_NAME) {
      continue;
    }
    if (!strcmp(call->a->text, "__zxv_declared_public")) {
      if (c->declared_public) {
        c99_error(c, call->line, call->file, "duplicate declared-public marker");
      }
      c->declared_public = 1;
      call->integer = 1;
    } else if (!strcmp(call->a->text, "__zxv_type_source")) {
      if (c->type_source) {
        c99_error(c, call->line, call->file, "duplicate module type declarations");
      }
      /* Join separate literal arguments so each declaration can stay within
         the C99 string literal limit, even for large module interfaces. */
      size_t size = 1;
      for (CExpr *arg = call->args; arg; arg = arg->next) {
        size += arg->length + 2;
      }
      char *text = node_memory(c, size);
      c->type_source = text;
      for (CExpr *arg = call->args; arg; arg = arg->next) {
        memcpy(text, binding_literal(c, arg), arg->length);
        text += arg->length;
        *text++ = '\n';
        if (arg->next) {
          *text++ = '\n';
        }
      }
      *text = 0;
      call->integer = 1;
    } else if (!strcmp(call->a->text, "__zxv_export") ||
               !strcmp(call->a->text, "__zxv_export_optional")) {
      CExport *binding = node_memory(c, sizeof *binding);
      binding->call = call;
      binding->name = binding_literal(c, call->args);
      if (!call->args->next) {
        c99_error(c, call->line, call->file, "expected __zxv_export(name, value)");
      }
      for (const char *p = binding->name; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '_' ||
              (p != binding->name && *p >= '0' && *p <= '9'))) {
          c99_error(c, call->line, call->file, "invalid export name '%s'",
                    binding->name);
        }
      }
      *next = binding;
      next = &binding->next;
    }
  }
}

/* Only a hosted main with a discarded stdio result and successful exit.
 * All other calls keep their C result, byte stream and exit semantics. */
Node *c99_print_program(C99 *c) {
  CFn *main = NULL;
  if (c->initializer || c->type_source || c->declared_public) {
    return NULL;
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && !fn->is_static) {
      if (strcmp(fn->name, "main") || fn->type->base->kind != C_INT ||
          fn->type->param_count || fn->type->variadic) {
        return NULL;
      }
      main = fn;
    }
  }
  if (!main || !main->body || main->body->kind != CS_BLOCK) {
    return NULL;
  }
  CStmt *stmt = main->body->list;
  if (!stmt || stmt->kind != CS_EXPR || !stmt->expr || stmt->expr->kind != CX_CALL) {
    return NULL;
  }
  CStmt *end = stmt->next;
  if (end && (end->next || end->kind != CS_RETURN || !end->expr ||
              end->expr->kind != CX_INT || end->expr->integer)) {
    return NULL;
  }
  CExpr *call = stmt->expr, *arg = call->args;
  if (call->a->kind != CX_NAME || !arg || arg->next || arg->kind != CX_STRING) {
    return NULL;
  }
  CVar *symbol = (CVar *)call->a->cast;
  CFn *fn = symbol ? symbol->function : NULL;
  const char *root = c->frontend->compiler_root;
  if (!fn || !fn->is_static || !fn->defined || !root ||
      strncmp(fn->file, root, strlen(root)) ||
      strcmp(fn->file + strlen(root), "/src/compiler/frontends/c99/include/stdio.h")) {
    return NULL;
  }
  size_t length = arg->length;
  for (size_t i = 0; i < length; i++) {
    if (!arg->text[i] || (unsigned char)arg->text[i] >= 128) {
      return NULL;
    }
  }
  if (!strcmp(fn->name, "printf")) {
    if (!length || arg->text[length - 1] != '\n' || memchr(arg->text, '%', length)) {
      return NULL;
    }
    length--;
  } else if (strcmp(fn->name, "puts")) {
    return NULL;
  }
  const Source *source = &c->module->source;
  size_t at = 0;
  for (size_t line = 1; line < stmt->line && at < source->length; at++) {
    line += source->text[at] == '\n';
  }
  return source_print_line(&c->module->source, at, arg->text, length);
}

void c99_parse(C99 *c) {
  c->measure_names = compiler_profile_enabled();
  c->name_lookups = c->name_probes = 0;
  push_scope(c);
  c->file_scope = c->scope;
  if (c->linux_c) {
    linux_names(c);
  }
  while (CURRENT_KIND(c) != C_TOK_END) {
    external_declaration(c);
  }
  if (!c->linux_c) {
    adapt_main(c);
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (!c->linux_c && fn->defined && !strcmp(fn->name, "zx_module_init")) {
      module_bindings(c, fn);
    }
  }
  for (CVar *var = c->file_scope->vars; var; var = var->next) {
    if (var->tentative && !var->defined) {
      var->defined = 1;
      if (var->type->kind == C_ARRAY && !var->type->count) {
        if (var->storage == 1) {
          c99_error(c, var->line, var->file, "incomplete static array '%s'", var->name);
        }
        var->type->count = 1;
      }
    }
  }
  /* The syntax tree retains spellings, all owned by the frontend arena. */
  free(c->input);
  c->input = NULL;
  source_free(&c->replacements);
  free(c->tokens);
  c->tokens = NULL;
  c->capacity_tokens = c->count = 0;
  c->at = NULL;
  pop_scope(c);
  compiler_profile_count("c99.names.lookups", c->name_lookups);
  compiler_profile_count("c99.names.probes", c->name_probes);
}
