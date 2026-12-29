#ifndef ZIRAN_C99_RECORD_FIELDS_H
#define ZIRAN_C99_RECORD_FIELDS_H

/* The scalar fields of records. Included by lower.c. */

enum {
  FIELD_LIMIT = 16,
  /* The most fields of a record that are passed as values, and the most values. */
  SPLIT_FIELDS = 4,
  SPLIT_VALUES = 16
};

typedef struct {
  uint32_t offset, load;
} CField;

/* An object of the frame, or the record parameter in LOCAL. */
typedef struct {
  uint32_t offset, size, placed, first, count;
  int64_t local;
  int memory, received;
  CField fields[FIELD_LIMIT];
} CObject;

static uint32_t field_width(uint32_t load) {
  static const unsigned char widths[] = {
      [ZX_LOAD_U8] = 1,  [ZX_LOAD_S8] = 1,  [ZX_LOAD_U16] = 2, [ZX_LOAD_S16] = 2,
      [ZX_LOAD_I32] = 4, [ZX_LOAD_I64] = 8, [ZX_LOAD_F64] = 8, [ZX_LOAD_POINTER] = 8};
  return widths[load];
}

static uint32_t field_type(uint32_t load) {
  return load == ZX_LOAD_I64 ? ZX01_I64 : load == ZX_LOAD_F64 ? ZX01_F64 : ZX01_I32;
}

static uint32_t field_store(uint32_t load) {
  static const unsigned char stores[] = {
      [ZX_LOAD_U8] = ZX_STORE_I8,   [ZX_LOAD_S8] = ZX_STORE_I8,
      [ZX_LOAD_U16] = ZX_STORE_I16, [ZX_LOAD_S16] = ZX_STORE_I16,
      [ZX_LOAD_I32] = ZX_STORE_I32, [ZX_LOAD_I64] = ZX_STORE_I64,
      [ZX_LOAD_F64] = ZX_STORE_F64, [ZX_LOAD_POINTER] = ZX_STORE_POINTER};
  return stores[load];
}

/* Adds the scalars of TYPE. Returns 0 for a type that has to stay in memory. */
static int object_fields(Emit *e, CObject *o, CType *type, size_t offset) {
  if ((type->qualifiers & C_QUAL_VOLATILE) || linear_dynamic(type) ||
      c99_is_nonreal(type) || type->kind == C_FLOAT) {
    return 0;
  }
  if (type->kind == C_RECORD) {
    if (!type->record || type->record->is_union) {
      return 0;
    }
    for (CMember *m = type->record->members; m; m = m->next) {
      if (m->bit_field || !object_fields(e, o, m->type, offset + m->offset)) {
        return 0;
      }
    }
    return 1;
  }
  if (type->kind == C_ARRAY) {
    if (!type->count || type->count > FIELD_LIMIT) {
      return 0;
    }
    size_t stride = c99_sizeof(e->m->c, type->base);
    for (size_t i = 0; i < type->count; i++) {
      if (!object_fields(e, o, type->base, offset + i * stride)) {
        return 0;
      }
    }
    return 1;
  }
  if (type->kind == C_FUNCTION || type->kind == C_VOID || o->count == FIELD_LIMIT) {
    return 0;
  }
  o->fields[o->count++] = (CField){(uint32_t)offset, linear_load_kind(e, type)};
  return 1;
}

/* Whether calls pass the fields of a record of this type instead of its address. */
static int split_record(Emit *e, CType *type, CObject *fields) {
  *fields = (CObject){0};
  return type->kind == C_RECORD && object_fields(e, fields, type, 0) && fields->count &&
         fields->count <= SPLIT_FIELDS;
}

/* Whether FN takes the fields of small records as values. Only the direct calls of its
 * own unit reach such a function, so no other code knows its parameters. */
static int splits_records(Emit *e, const CFn *fn) {
  size_t count = 0, values = 1;
  int records = 0;
  if (!fn->is_static || !fn->body || fn->needs_closure || fn->reads_arguments ||
      fn->number_entry || fn->type->variadic) {
    return 0;
  }
  for (const CVar *p = fn->params; p; p = p->next, count++) {
    CObject fields;
    int split = split_record(e, p->type, &fields);
    records |= split;
    values += split ? fields.count : 1;
  }
  return records && values <= SPLIT_VALUES && count == fn->type->param_count;
}

/* Read the fields of the record at ADDRESS into WORDS. */
static size_t field_values(Emit *e, uint32_t address, const CObject *fields,
                           uint32_t *words) {
  for (uint32_t i = 0; i < fields->count; i++) {
    words[i] = TEMP(e, TYPED_LOAD, fields->fields[i].load,
                    linear_offset(e, address, fields->fields[i].offset));
  }
  return fields->count;
}

#endif
