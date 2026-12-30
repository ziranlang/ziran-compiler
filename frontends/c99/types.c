#include "c99.h"
#include <stdlib.h>
#include <string.h>

/* Type algebra for the portable C99 target: char 8-bit signed, short 16,
 * int 32, long 64, long long 64, pointer 8, float binary32, double binary64.
 * Layout follows the C alignment rules with natural scalar alignment. */
CType *c99_int_type(int kind) {
  /* Preserve one canonical address per primitive across translation units. */
  static CType types[C_DOUBLE_COMPLEX + 1] = {
      [C_VOID] = {.kind = C_VOID},
      [C_BOOL] = {.kind = C_BOOL, .is_unsigned = 1},
      [C_CHAR] = {.kind = C_CHAR},
      [C_SCHAR] = {.kind = C_SCHAR},
      [C_UCHAR] = {.kind = C_UCHAR, .is_unsigned = 1},
      [C_SHORT] = {.kind = C_SHORT},
      [C_USHORT] = {.kind = C_USHORT, .is_unsigned = 1},
      [C_INT] = {.kind = C_INT},
      [C_UINT] = {.kind = C_UINT, .is_unsigned = 1},
      [C_LONG] = {.kind = C_LONG},
      [C_ULONG] = {.kind = C_ULONG, .is_unsigned = 1},
      [C_LLONG] = {.kind = C_LLONG},
      [C_ULLONG] = {.kind = C_ULLONG, .is_unsigned = 1},
      [C_FLOAT] = {.kind = C_FLOAT},
      [C_DOUBLE] = {.kind = C_DOUBLE},
      [C_FLOAT_IMAGINARY] = {.kind = C_FLOAT_IMAGINARY},
      [C_DOUBLE_IMAGINARY] = {.kind = C_DOUBLE_IMAGINARY},
      [C_FLOAT_COMPLEX] = {.kind = C_FLOAT_COMPLEX},
      [C_DOUBLE_COMPLEX] = {.kind = C_DOUBLE_COMPLEX},
  };
  static CType long_double = {.kind = C_LONG_DOUBLE};
  return (unsigned)kind <= C_DOUBLE_COMPLEX ? &types[kind]
         : kind == C_LONG_DOUBLE            ? &long_double
                                            : NULL;
}

CType *c99_new_type(C99 *c, int kind) {
  CType *t = source_alloc(&c->frontend->arena, sizeof *t);
  *t = (CType){.kind = kind};
  return t;
}

int c99_is_complex(CType *t) {
  return t->kind == C_FLOAT_COMPLEX || t->kind == C_DOUBLE_COMPLEX;
}

/* The primitive kinds in c99.h are contiguous. Enums follow the derived types. */
int c99_is_integer(CType *t) {
  return (unsigned)t->kind - C_BOOL <= C_ULLONG - C_BOOL || t->kind == C_ENUM;
}

int c99_is_arithmetic(CType *t) {
  return (unsigned)t->kind - C_BOOL <= C_DOUBLE_COMPLEX - C_BOOL || t->kind == C_ENUM ||
         t->kind == C_LONG_DOUBLE;
}

int c99_is_wide_integer(CType *t) {
  return c99_is_integer(t) && c99_width(t) == 8;
}

int c99_is_scalar(CType *t) {
  return c99_is_arithmetic(t) || t->kind == C_POINTER || t->kind == C_VALUE;
}

size_t c99_width(CType *t) {
  switch (t->kind) {
  case C_BOOL:
  case C_CHAR:
  case C_SCHAR:
  case C_UCHAR:
    return 1;
  case C_SHORT:
  case C_USHORT:
    return 2;
  case C_INT:
  case C_UINT:
  case C_VALUE:
    return 4;
  case C_ENUM:
    return t->count == 8 ? 8 : 4; /* 8 only in C for Linux */
  case C_LONG:
  case C_ULONG:
  case C_LLONG:
  case C_ULLONG:
    return 8;
  case C_FLOAT_IMAGINARY:
  case C_FLOAT:
    return 4;
  case C_DOUBLE_IMAGINARY:
  case C_DOUBLE:
  case C_FLOAT_COMPLEX:
    return 8;
  case C_DOUBLE_COMPLEX:
  case C_LONG_DOUBLE:
  case C_VECTOR:
    return 16;
  case C_POINTER:
  case C_FUNCTION:
    return 8;
  default:
    return 0;
  }
}

size_t c99_align(CType *t) {
  if (t->align) {
    return t->align;
  }
  if (c99_is_nonreal(t)) {
    return c99_width(c99_component_type(t));
  }
  switch (t->kind) {
  case C_ARRAY:
    return c99_align(t->base);
  case C_RECORD:
    return t->record->align;
  default:
    return c99_width(t) ? c99_width(t) : 1;
  }
}

/* The layout of System V for x86-64, with GNU's `packed` and `aligned`. */
static void linux_record(C99 *c, CRecord *record) {
  uint64_t bits = 0, size = 0; /* bits: where the next member of a struct can begin */
  size_t align = 1;
  for (CMember *m = record->members; m; m = m->next) {
    int packed = record->packed || m->packed;
    size_t natural = packed ? 1 : c99_align(m->type);
    size_t member_align = m->align > natural ? m->align : natural;
    int flexible = m->type->kind == C_ARRAY && !m->type->count;
    if (m->type->kind == C_RECORD && !m->type->record->complete) {
      c99_error(c, m->line, c->file, "member %s has an incomplete type", m->name);
    }
    uint64_t bytes = flexible ? 0 : c99_sizeof(c, m->type);
    if (bytes >= UINT64_MAX / 32 || size >= UINT64_MAX / 32) {
      c99_error(c, m->line, c->file, "the size of a struct is too large");
    }
    if (record->is_union) {
      bits = 0;
    }
    if (m->bit_field) {
      if (packed || m->align) {
        c99_error(c, m->line, c->file,
                  "a packed or aligned bit-field is not supported");
      }
      uint64_t unit = bytes * 8;
      if (!m->bit_width) {
        bits = (bits + unit - 1) / unit * unit;
        continue;
      }
      if (bits / unit != (bits + m->bit_width - 1) / unit) {
        bits = (bits + unit - 1) / unit * unit;
      }
      m->offset = (size_t)(bits / unit * bytes);
      m->bit_offset = (unsigned)(bits % unit);
      bits += m->bit_width;
      if (m->name && member_align > align) {
        align = member_align;
      }
    } else {
      uint64_t at = (bits + 7) / 8;
      at = (at + member_align - 1) / member_align * member_align;
      m->offset = (size_t)at;
      bits = (at + bytes) * 8;
      if (member_align > align) {
        align = member_align;
      }
    }
    if ((bits + 7) / 8 > size) {
      size = (bits + 7) / 8;
    }
  }
  if (record->least_align > align) {
    align = record->least_align;
  }
  record->size = (size_t)((size + align - 1) / align * align);
  record->align = align;
  record->complete = 1;
}

void c99_complete_record(C99 *c, CRecord *record) {
  if (record->complete) {
    return;
  }
  if (c->linux_c) {
    linux_record(c, record);
    return;
  }
  size_t offset = 0, align = 1;
  size_t unit_offset = 0, unit_size = 0;
  unsigned unit_used = 0;
  for (CMember *m = record->members; m; m = m->next) {
    size_t member_align = c99_align(m->type);
    int flexible = m->type->kind == C_ARRAY && !m->type->count;
    if (flexible && (record->is_union || m->next || m == record->members)) {
      c99_error(c, c->line, c->file,
                "flexible array must follow another member at the end of a struct");
    }
    if (flexible) {
      if (m->type->base->kind == C_RECORD && !m->type->base->record->complete) {
        c99_error(c, c->line, c->file,
                  "flexible array requires a complete element type");
      }
      (void)c99_sizeof(c, m->type->base);
    }
    /* C99 6.7.2.1: the final incomplete array contributes alignment and an
     * addressable member offset, but no elements to the enclosing size. */
    size_t member_size = flexible ? 0 : c99_sizeof(c, m->type);
    if (member_align > align) {
      align = member_align;
    }
    if (m->bit_field && !record->is_union) {
      if (!m->bit_width) {
        offset = (offset + member_align - 1) / member_align * member_align;
        unit_size = unit_used = 0;
        m->offset = offset;
        continue;
      }
      if (unit_size != member_size || unit_used + m->bit_width > member_size * 8) {
        offset = (offset + member_align - 1) / member_align * member_align;
        unit_offset = offset;
        unit_size = member_size;
        unit_used = 0;
        offset += member_size;
      }
      m->offset = unit_offset;
      m->bit_offset = unit_used;
      unit_used += m->bit_width;
      continue;
    }
    unit_size = unit_used = 0;
    if (record->is_union) {
      m->offset = 0;
      if (member_size > offset) {
        offset = member_size;
      }
    } else {
      offset = (offset + member_align - 1) / member_align * member_align;
      m->offset = offset;
      offset += member_size;
    }
  }
  record->size = (offset + align - 1) / align * align;
  record->align = align;
  record->complete = 1;
}

size_t c99_sizeof(C99 *c, CType *t) {
  switch (t->kind) {
  case C_VOID:
    c99_error(c, c->line, c->file, "sizeof(void) is not defined");
  case C_ARRAY: {
    if (!t->count && !t->unspecified) {
      c99_error(c, c->line, c->file, "array size is not known");
    }
    size_t element = c99_sizeof(c, t->base);
    if (element && t->count > SIZE_MAX / element) {
      c99_error(c, c->line, c->file, "array size exceeds the portable address range");
    }
    return t->count * element;
  }
  case C_RECORD:
    if (!t->record->complete) {
      if (c->linux_c) {
        c99_error(c, c->line, c->file, "the size of %s %s is not known",
                  t->record->is_union ? "union" : "struct", t->record->tag);
      }
      c99_complete_record(c, t->record);
    }
    return t->record->size;
  case C_FUNCTION:
    if (c->linux_c) {
      return 1;
    }
    /* fall through */
  default:
    return c99_width(t);
  }
}

/* Integer promotion: small types become int. */
CType *c99_promote(C99 *c, CType *t) {
  (void)c;
  switch (t->kind) {
  case C_BOOL:
  case C_CHAR:
  case C_SCHAR:
  case C_UCHAR:
  case C_SHORT:
  case C_USHORT:
    return c99_int_type(C_INT);
    return c99_int_type(C_INT);
  case C_ENUM:
    /* In C for Linux an enum can be unsigned, or wider than an int. */
    return c99_int_type(t->count == 8    ? t->is_unsigned ? C_ULONG : C_LONG
                        : t->is_unsigned ? C_UINT
                                         : C_INT);
  default:
    return t;
  }
}

CType *c99_size_type(C99 *c) {
  return c99_int_type(c->linux_c ? C_ULONG : C_UINT);
}

CType *c99_difference_type(C99 *c) {
  return c99_int_type(c->linux_c ? C_LONG : C_INT);
}

static int integer_rank(CType *t) {
  switch (t->kind) {
  case C_LONG:
  case C_ULONG:
    return 2;
  case C_LLONG:
  case C_ULLONG:
    return 3;
  default:
    return 1;
  }
}

/* Usual arithmetic conversions after promotion. Long long has higher rank
 * than long even though both have the same width in the portable ABI. */
CType *c99_usual(C99 *c, CType *a, CType *b) {
  (void)c;
  a = c99_promote(c, a);
  b = c99_promote(c, b);
  if (c99_is_nonreal(a) || c99_is_nonreal(b)) {
    int full = a->kind == C_DOUBLE_IMAGINARY || b->kind == C_DOUBLE_IMAGINARY ||
               a->kind == C_DOUBLE_COMPLEX || b->kind == C_DOUBLE_COMPLEX ||
               a->kind == C_DOUBLE || b->kind == C_DOUBLE;
    if (c99_is_imaginary(a) && c99_is_imaginary(b)) {
      return c99_int_type(full ? C_DOUBLE_IMAGINARY : C_FLOAT_IMAGINARY);
    }
    return c99_int_type(full ? C_DOUBLE_COMPLEX : C_FLOAT_COMPLEX);
  }
  if (a->kind == C_LONG_DOUBLE || b->kind == C_LONG_DOUBLE) {
    return a->kind == C_LONG_DOUBLE ? a : b;
  }
  if (a->kind == C_DOUBLE || b->kind == C_DOUBLE) {
    return c99_int_type(C_DOUBLE);
  }
  if (a->kind == C_FLOAT || b->kind == C_FLOAT) {
    return c99_int_type(C_FLOAT);
  }
  if (integer_rank(a) < integer_rank(b)) {
    CType *lower = a;
    a = b;
    b = lower;
  }
  if (a->is_unsigned || !b->is_unsigned || c99_width(a) > c99_width(b)) {
    return a;
  }
  if (integer_rank(a) == integer_rank(b)) {
    return b;
  }
  return c99_int_type(C_ULLONG);
}

typedef struct {
  CRecord *left, *right;
} RecordPair;

typedef struct {
  RecordPair *items;
  size_t count, capacity;
  RecordPair local[32];
} RecordPairs;

/* A mismatch immediately rejects the entire comparison. Both active cycles
 * and shared subgraphs can therefore reuse a pair until the top-level call
 * returns. Only publish matches once the whole comparison succeeds. */
static int visited_record(RecordPairs *pairs, CRecord *a, CRecord *b) {
  for (size_t i = 0; i < pairs->count; i++) {
    if (pairs->items[i].left == a && pairs->items[i].right == b) {
      return 1;
    }
  }
  if (pairs->count == pairs->capacity) {
    size_t capacity = pairs->capacity * 2;
    RecordPair *items = malloc(capacity * sizeof *items);
    if (!items) {
      abort();
    }
    memcpy(items, pairs->items, pairs->count * sizeof *items);
    if (pairs->items != pairs->local) {
      free(pairs->items);
    }
    pairs->items = items;
    pairs->capacity = capacity;
  }
  pairs->items[pairs->count++] = (RecordPair){a, b};
  return 0;
}

static int same_name(const char *a, const char *b) {
  return a == b || (a && b && !strcmp(a, b));
}

static int anonymous_record(CRecord *record) {
  /* Parser-generated names distinguish records within a unit, but are not
   * C tags that must match when comparing declarations across units. */
  return record->tag && !strncmp(record->tag, "<anonymous.", 11);
}

static int compatible_enums(CEnum *a, CEnum *b, int same_unit) {
  if (a == b) {
    return 1;
  }
  if (same_unit || !same_name(a->tag, b->tag) || a->count != b->count) {
    return 0;
  }
  for (CEnumerator *item = a->members; item; item = item->next) {
    CEnumerator *other = b->members;
    while (other && strcmp(item->name, other->name)) {
      other = other->next;
    }
    if (!other || item->value != other->value) {
      return 0;
    }
  }
  return 1;
}

/* Source units usually contribute one definition per tag. Bound storage
 * for large builds and check the exact pointer even when units collide. */
enum { LINK_SLOTS = 128 };

/* Tags in separate translation units have separate type objects. Compare
 * their declarations and layouts, remembering recursive record pairs. */
static int compatible_type(CType *a, CType *b, RecordPairs *seen, int same_unit,
                           int ignore_qualifiers) {
  if (a == b) {
    return 1;
  }
  if (!a || !b || a->is_unsigned != b->is_unsigned ||
      (!ignore_qualifiers && a->qualifiers != b->qualifiers)) {
    return 0;
  }
  if (a->kind != b->kind) {
    /* The portable ABI represents C enums as signed int. */
    return (a->kind == C_ENUM && b->kind == C_INT) ||
           (a->kind == C_INT && b->kind == C_ENUM);
  }
  switch (a->kind) {
  case C_POINTER:
    return compatible_type(a->base, b->base, seen, same_unit, 0);
  case C_ARRAY:
    return (!a->count || !b->count || a->count == b->count) &&
           compatible_type(a->base, b->base, seen, same_unit, 0);
  case C_FUNCTION:
    if (a->param_count != b->param_count || a->variadic != b->variadic ||
        !compatible_type(a->base, b->base, seen, same_unit, 0)) {
      return 0;
    }
    for (size_t i = 0; i < a->param_count; i++) {
      if (!compatible_type(a->params[i], b->params[i], seen, same_unit, 1)) {
        return 0;
      }
    }
    return 1;
  case C_ENUM:
    return compatible_enums(a->enumeration, b->enumeration, same_unit);
  case C_RECORD: {
    CRecord *ar = a->record, *br = b->record;
    if (ar == br) {
      return 1;
    }
    if (same_unit) {
      return 0;
    }
    if (ar->linked_match == br ||
        (ar->linked_units &&
         ar->linked_units[br->unit->module->index % LINK_SLOTS] == br)) {
      return 1;
    }
    if (ar->is_union != br->is_union ||
        (!same_name(ar->tag, br->tag) &&
         !(anonymous_record(ar) && anonymous_record(br)))) {
      return 0;
    }
    if (!ar->complete || !br->complete) {
      return 1;
    }
    if (ar->size != br->size || ar->align != br->align) {
      return 0;
    }
    if (visited_record(seen, ar, br)) {
      return 1;
    }
    CMember *am = ar->members, *bm = br->members;
    if (ar->is_union) {
      size_t count_a = 0, count_b = 0;
      for (; bm; bm = bm->next) {
        count_b++;
      }
      for (; am; am = am->next) {
        for (bm = br->members; bm && !same_name(am->name, bm->name); bm = bm->next) {
        }
        if (!bm || am->bit_field != bm->bit_field || am->bit_width != bm->bit_width ||
            am->bit_offset != bm->bit_offset ||
            !compatible_type(am->type, bm->type, seen, same_unit, 0)) {
          return 0;
        }
        count_a++;
      }
      return count_a == count_b;
    }
    for (; am && bm; am = am->next, bm = bm->next) {
      if (am->offset != bm->offset || am->bit_field != bm->bit_field ||
          am->bit_width != bm->bit_width || am->bit_offset != bm->bit_offset ||
          !same_name(am->name, bm->name) ||
          !compatible_type(am->type, bm->type, seen, same_unit, 0)) {
        return 0;
      }
    }
    return !am && !bm;
  }
  default:
    return 1;
  }
}

int c99_compatible_type(CType *left, CType *right, int same_unit) {
  RecordPairs pairs;
  pairs.items = pairs.local;
  pairs.count = 0;
  pairs.capacity = sizeof pairs.local / sizeof *pairs.local;
  int result = compatible_type(left, right, &pairs, same_unit, 0);
  /* Only the linker compares separate units, after all tags are final.
   * Keep a bounded set of exact partners per record. Compatibility through an
   * incomplete tag is not transitive, so never chain these matches. */
  if (result && !same_unit) {
    for (size_t i = 0; i < pairs.count; i++) {
      CRecord *record = pairs.items[i].left;
      CRecord *partner = pairs.items[i].right;
      if (!record->linked_match) {
        record->linked_match = partner;
      } else {
        if (!record->linked_units) {
          record->linked_units =
              source_alloc(&record->unit->frontend->arena,
                           LINK_SLOTS * sizeof *record->linked_units);
        }
        record->linked_units[partner->unit->module->index % LINK_SLOTS] = partner;
      }
    }
  }
  if (pairs.items != pairs.local) {
    free(pairs.items);
  }
  return result;
}

CExpr *c99_string_initializer(CType *type, CExpr *init) {
  if (type->kind != C_ARRAY ||
      (type->base->kind != C_CHAR && type->base->kind != C_SCHAR &&
       type->base->kind != C_UCHAR && type->base->kind != C_INT)) {
    return NULL;
  }
  if (init->kind == CX_INITIALIZER && init->args && !init->args->next) {
    init = init->args;
  }
  return init->kind == CX_STRING && c99_width(type->base) == c99_width(init->type->base)
             ? init
             : NULL;
}
