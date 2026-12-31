/* Stack objects become registers, see objects.h. */
#include "objects.h"
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *format, ...);

enum { MOST_PIECES = 12, MOST_BYTES = 128, TEMPORARIES = 32 };

/* Bytes of an object that live in a register of their own. */
typedef struct {
  uint32_t reg;
  unsigned char at, size;
  uint32_t as_float, as_integer; /* how many accesses want which type */
} Piece;

typedef struct {
  Piece pieces[MOST_PIECES]; /* in the order of their places */
  uint32_t count;
  uint32_t group; /* another object that is moved to or from this one, or itself */
  unsigned char split;
  /* Of the group: whether bytes come from memory, and whether they go there. */
  unsigned char comes, goes;
} Object;

/* What is known about a register: the address of a byte of an object, or nothing. */
typedef struct {
  uint32_t object; /* plus one */
  int64_t at;
  uint32_t writes, def;
} Register;

typedef struct {
  MachineFunction *f;
  Object *objects;
  Register *registers;
  uint32_t temporaries[TEMPORARIES][2]; /* object and size */
  uint32_t temporary_count;
  uint64_t in_use; /* the temporaries of the current call */
  int changed;
} Splitter;

static void *zeroed(size_t count, size_t size) {
  void *memory = calloc(count ? count : 1, size);
  if (!memory) {
    zx_error("out of memory");
  }
  return memory;
}

/* ---------- addresses ---------- */

/* Finds the registers that always hold the address of the same place in an object. */
static void find_addresses(Splitter *s) {
  const MachineFunction *f = s->f;
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    s->registers[k].writes = 1;
    s->registers[k].def = MACHINE_NONE;
  }
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      s->registers[op->to].writes++;
      s->registers[op->to].def = (uint32_t)i;
    }
    if (op->op == MO_OVERFLOW) {
      s->registers[op->c].writes++;
      s->registers[op->c].def = MACHINE_NONE;
    }
  }
  for (int again = 1; again;) {
    again = 0;
    for (size_t i = 0; i < f->count; i++) {
      const MachineOp *op = f->code + i;
      Register *to = op->to == MACHINE_NONE ? NULL : s->registers + op->to;
      if (!to || to->object || to->writes != 1) {
        continue;
      }
      if (op->op == MO_STACK) {
        *to = (Register){op->a + 1, op->value, 1, to->def};
      } else if (op->op == MO_COPY && s->registers[op->a].object) {
        const Register *from = s->registers + op->a;
        *to = (Register){from->object, from->at, 1, to->def};
      } else if (op->op == MO_ADD && op->type == MT_I64) {
        const Register *a = s->registers + op->a, *b = s->registers + op->b;
        if (b->object && !a->object) {
          const Register *swapped = a;
          a = b;
          b = swapped;
        }
        if (!a->object || b->writes != 1 || b->def == MACHINE_NONE ||
            f->code[b->def].op != MO_CONST) {
          continue;
        }
        *to = (Register){a->object, a->at + f->code[b->def].value, 1, to->def};
      }
      again |= to->object != 0;
    }
  }
}

static void keep_in_memory(Splitter *s, uint32_t object) {
  if (s->objects[object].split) {
    s->objects[object].split = 0;
    s->changed = 1;
  }
}

/* A use of register R that needs a real address. */
static void needs_address(Splitter *s, uint32_t r) {
  if (r != MACHINE_NONE && s->registers[r].object) {
    keep_in_memory(s, s->registers[r].object - 1);
  }
}

/* The object that SIZE bytes at R + VALUE are in, if it is one to split. */
static Object *split_at(Splitter *s, uint32_t r, int64_t value, uint64_t size,
                        uint32_t *at) {
  const Register *from = s->registers + r;
  if (r == MACHINE_NONE || !from->object || !s->objects[from->object - 1].split) {
    return NULL;
  }
  int64_t first = from->at + value;
  if (first < 0 || (uint64_t)first + size > s->f->objects[from->object - 1].size) {
    keep_in_memory(s, from->object - 1);
    return NULL;
  }
  *at = (uint32_t)first;
  return s->objects + from->object - 1;
}

/* ---------- pieces ---------- */

/* The piece of O for SIZE bytes at AT. An object with pieces that overlap stays. */
static Piece *add_piece(Splitter *s, Object *o, uint32_t at, uint32_t size) {
  uint32_t k = 0;
  while (k < o->count && o->pieces[k].at + o->pieces[k].size <= at) {
    k++;
  }
  if (k < o->count && o->pieces[k].at == at && o->pieces[k].size == size) {
    return o->pieces + k;
  }
  if ((k < o->count && o->pieces[k].at < at + size) || o->count == MOST_PIECES) {
    keep_in_memory(s, (uint32_t)(o - s->objects));
    return NULL;
  }
  memmove(o->pieces + k + 1, o->pieces + k, (o->count - k) * sizeof *o->pieces);
  o->pieces[k] = (Piece){.at = (unsigned char)at, .size = (unsigned char)size};
  o->count++;
  s->changed = 1;
  return o->pieces + k;
}

static uint32_t load_size(unsigned kind) {
  static const unsigned char sizes[ML_KINDS] = {1, 1, 2, 2, 4, 8, 4, 8, 16};
  return sizes[kind];
}

static uint32_t store_size(unsigned kind) {
  static const unsigned char sizes[MS_KINDS] = {1, 2, 4, 8, 4, 8, 16};
  return sizes[kind];
}

static uint32_t root(const Splitter *s, uint32_t object) {
  while (s->objects[object].group != object) {
    object = s->objects[object].group;
  }
  return object;
}

static int is_struct(const MachineValue *v) {
  return !v->type && v->size;
}

/* Bytes that a move, call or return takes from an object or puts into one. */
typedef struct {
  Object *object;
  uint32_t at;
  uint64_t size;
} Range;

typedef void OnRange(Splitter *, const Range *to, const Range *from);

/* Calls ON for everything that copies whole ranges, to or from memory if one is NULL.
 */
static void each_range(Splitter *s, OnRange *on) {
  const MachineFunction *f = s->f;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    Range to = {0}, from = {0};
    if (op->op == MO_MOVE || op->op == MO_FILL) {
      to.size = from.size = (uint64_t)op->value;
      to.object = split_at(s, op->a, 0, to.size, &to.at);
      if (op->op == MO_MOVE) {
        from.object = split_at(s, op->b, 0, from.size, &from.at);
      }
      if (to.object || from.object) {
        on(s, to.object ? &to : NULL, from.object ? &from : NULL);
      }
    } else if (op->op == MO_CALL || op->op == MO_CALL_VALUE) {
      const MachineCall *call = f->calls + op->b;
      for (uint32_t k = 0; k < call->count; k++) {
        const MachineValue *v = f->arguments + call->arguments + k;
        from.size = v->size;
        from.object = is_struct(v) ? split_at(s, v->reg, 0, v->size, &from.at) : NULL;
        if (from.object) {
          on(s, NULL, &from);
        }
      }
      to.size = call->result.size;
      to.object = is_struct(&call->result)
                      ? split_at(s, call->result.reg, 0, to.size, &to.at)
                      : NULL;
      if (to.object) {
        on(s, &to, NULL);
      }
    } else if (op->op == MO_RETURN && is_struct(&f->result)) {
      from.size = f->result.size;
      from.object = split_at(s, op->a, 0, from.size, &from.at);
      if (from.object) {
        on(s, NULL, &from);
      }
    }
  }
}

static void join(Splitter *s, const Range *to, const Range *from) {
  if (to && from) {
    uint32_t a = root(s, (uint32_t)(to->object - s->objects));
    s->objects[a].group = root(s, (uint32_t)(from->object - s->objects));
  }
}

static void mark(Splitter *s, const Range *to, const Range *from) {
  const Object *known = to ? to->object : from->object;
  Object *group = s->objects + root(s, (uint32_t)(known - s->objects));
  group->comes |= !from;
  group->goes |= !to;
}

/* Gives TO the pieces of FROM within the range. A piece across its border stops both.
 */
static void copy_pieces(Splitter *s, const Range *to, const Range *from) {
  for (uint32_t k = 0; k < from->object->count && from->object->split; k++) {
    Piece piece = from->object->pieces[k];
    uint32_t end = piece.at + piece.size;
    if (end <= from->at || piece.at >= from->at + from->size) {
      continue;
    }
    if (piece.at < from->at || end > from->at + from->size) {
      keep_in_memory(s, (uint32_t)(from->object - s->objects));
    } else if (to) {
      add_piece(s, to->object, piece.at - from->at + to->at, piece.size);
    }
  }
}

static void share_pieces(Splitter *s, const Range *to, const Range *from) {
  if (from) {
    copy_pieces(s, to && to->object->split ? to : NULL, from);
  }
  if (to && to->object->split) {
    copy_pieces(s, from && from->object->split ? from : NULL, to);
  }
}

/* Bytes that come from memory and go there again need pieces even if nothing here looks
 * at them. */
static void fill_gaps(Splitter *s, const Range *to, const Range *from) {
  const Range *range = to ? to : from;
  Object *o = range->object;
  const Object *group = s->objects + root(s, (uint32_t)(o - s->objects));
  uint32_t end = range->at + (uint32_t)range->size;
  if (!group->comes || !group->goes) {
    return;
  }
  for (uint32_t at = range->at, k = 0; at < end && o->split;) {
    while (k < o->count && o->pieces[k].at + o->pieces[k].size <= at) {
      k++;
    }
    uint32_t next = k < o->count && o->pieces[k].at < end ? o->pieces[k].at : end;
    if (at >= next) {
      at = (uint32_t)o->pieces[k].at + o->pieces[k].size;
      continue;
    }
    uint32_t size = 8;
    while (at % size || at + size > next) {
      size /= 2;
    }
    add_piece(s, o, at, size);
    at += size;
  }
}

/* The pieces that loads and stores want. Other uses of an address keep the object. */
static void direct_pieces(Splitter *s) {
  const MachineFunction *f = s->f;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    uint32_t at;
    Object *o;
    Piece *piece;
    switch (op->op) {
    case MO_LOAD:
    case MO_STORE: {
      uint32_t size = op->op == MO_LOAD ? load_size(op->kind) : store_size(op->kind);
      if (op->is_volatile) {
        needs_address(s, op->a);
      }
      if (op->op == MO_STORE) {
        needs_address(s, op->b);
      }
      o = split_at(s, op->a, op->value, size, &at);
      piece = o ? add_piece(s, o, at, size) : NULL;
      if (piece) {
        *(op->type == MT_F32 || op->type == MT_F64 ? &piece->as_float
                                                   : &piece->as_integer) += 1;
      }
      break;
    }
    case MO_MOVE:
    case MO_FILL:
      if (op->is_volatile) {
        needs_address(s, op->a);
        needs_address(s, op->op == MO_MOVE ? op->b : MACHINE_NONE);
      }
      break;
    case MO_CALL:
    case MO_CALL_VALUE: {
      const MachineCall *call = f->calls + op->b;
      for (uint32_t k = 0; k < call->count; k++) {
        const MachineValue *v = f->arguments + call->arguments + k;
        if (!is_struct(v)) {
          needs_address(s, v->reg);
        }
      }
      needs_address(s, op->op == MO_CALL_VALUE ? op->a : MACHINE_NONE);
      break;
    }
    case MO_RETURN:
      if (!is_struct(&f->result)) {
        needs_address(s, op->a);
      }
      break;
    case MO_STACK:
    case MO_SYMBOL:
    case MO_JUMP:
      break;
    case MO_COPY:
    case MO_ADD:
      if (!s->registers[op->to].object) {
        needs_address(s, op->a);
        needs_address(s, op->b);
      }
      break;
    default:
      needs_address(s, op->a);
      needs_address(s,
                    op->op == MO_BRANCH || op->op == MO_SWITCH ? MACHINE_NONE : op->b);
      needs_address(s, op->op == MO_BRANCH ? MACHINE_NONE : op->c);
    }
  }
}

static int find_pieces(Splitter *s) {
  const MachineFunction *f = s->f;
  int any = 0;
  for (size_t i = 0; i < f->object_count; i++) {
    s->objects[i].split = f->objects[i].size && f->objects[i].size <= MOST_BYTES;
  }
  /* Each round starts again without the objects that turned out to stay in memory. */
  for (int again = 1; again;) {
    for (uint32_t i = 0; i < f->object_count; i++) {
      s->objects[i].count = s->objects[i].comes = s->objects[i].goes = 0;
      s->objects[i].group = i;
    }
    uint32_t before = 0, after = 0;
    for (size_t i = 0; i < f->object_count; i++) {
      before += s->objects[i].split;
    }
    direct_pieces(s);
    each_range(s, join);
    each_range(s, mark);
    do {
      s->changed = 0;
      each_range(s, share_pieces);
      each_range(s, fill_gaps);
    } while (s->changed);
    for (size_t i = 0; i < f->object_count; i++) {
      after += s->objects[i].split;
    }
    again = before != after;
    any = after != 0;
  }
  return any;
}

static unsigned piece_type(const Piece *piece) {
  int is_float = piece->as_float > piece->as_integer;
  return piece->size == 16              ? MT_V128
         : piece->size == 8             ? is_float ? MT_F64 : MT_I64
         : piece->size == 4 && is_float ? MT_F32
                                        : MT_I32;
}

static void give_registers(Splitter *s) {
  for (size_t i = 0; i < s->f->object_count; i++) {
    Object *o = s->objects + i;
    for (uint32_t k = 0; k < o->count && o->split; k++) {
      o->pieces[k].reg = machine_register(s->f, piece_type(o->pieces + k));
    }
  }
}

/* ---------- the new code ---------- */

/* TO = FROM, which has another type if one of the two is a float. */
static void copy(MachineFunction *f, uint32_t to, uint32_t from) {
  unsigned type = f->types[from], result = f->types[to];
  MachineOp *op = machine_op(f, type == result ? MO_COPY : MO_CONVERT, type, to, from,
                             MACHINE_NONE);
  if (type != result) {
    op->kind = MV_BITS;
    op->result = (unsigned char)result;
  }
}

static void load_piece(MachineFunction *f, const Piece *piece, uint32_t base,
                       int64_t at) {
  static const unsigned char kinds[MT_TYPES] = {0,      ML_I32, ML_I64,
                                                ML_F32, ML_F64, ML_V128};
  unsigned type = f->types[piece->reg];
  MachineOp *op = machine_op(f, MO_LOAD, type, piece->reg, base, MACHINE_NONE);
  op->aliases = 1;
  op->kind = piece->size == 1 ? ML_U8 : piece->size == 2 ? ML_U16 : kinds[type];
  op->value = at;
}

static void store_piece(MachineFunction *f, const Piece *piece, uint32_t base,
                        int64_t at) {
  static const unsigned char kinds[MT_TYPES] = {0,      MS_I32, MS_I64,
                                                MS_F32, MS_F64, MS_V128};
  unsigned type = f->types[piece->reg];
  MachineOp *op = machine_op(f, MO_STORE, type, MACHINE_NONE, base, piece->reg);
  op->aliases = 1;
  op->kind = piece->size == 1 ? MS_I8 : piece->size == 2 ? MS_I16 : kinds[type];
  op->value = at;
}

/* Copies a range of an object to the memory at BASE, or from there. */
static void with_memory(Splitter *s, const Range *range, uint32_t base, int stores) {
  const Object *o = range->object;
  for (uint32_t k = 0; k < o->count; k++) {
    const Piece *piece = o->pieces + k;
    if (piece->at >= range->at && piece->at < range->at + range->size) {
      (stores ? store_piece : load_piece)(s->f, piece, base, piece->at - range->at);
    }
  }
}

static void between_objects(Splitter *s, const Range *to, const Range *from) {
  for (uint32_t k = 0; k < from->object->count; k++) {
    const Piece *piece = from->object->pieces + k;
    if (piece->at < from->at || piece->at >= from->at + from->size) {
      continue;
    }
    const Piece *target = to->object->pieces;
    while (target->at != piece->at - from->at + to->at) {
      target++;
    }
    if (target != piece) {
      copy(s->f, target->reg, piece->reg);
    }
  }
}

static void fill_object(Splitter *s, const Range *range, unsigned byte) {
  MachineFunction *f = s->f;
  for (uint32_t k = 0; k < range->object->count; k++) {
    const Piece *piece = range->object->pieces + k;
    unsigned type = f->types[piece->reg];
    if (piece->at < range->at || piece->at >= range->at + range->size) {
      continue;
    }
    if (type == MT_V128) {
      uint32_t value = machine_register(f, MT_I32);
      machine_op(f, MO_CONST, MT_I32, value, MACHINE_NONE, MACHINE_NONE)->value = byte;
      machine_op(f, MO_VECTOR, MT_V128, piece->reg, value, MACHINE_NONE)->kind =
          MX_SET1_8;
      continue;
    }
    uint64_t value = byte * 0x0101010101010101u;
    value = piece->size == 8 ? value : value & (((uint64_t)1 << 8 * piece->size) - 1);
    machine_op(f, MO_CONST, type, piece->reg, MACHINE_NONE, MACHINE_NONE)->value =
        type == MT_I32 ? (int32_t)value : (int64_t)value;
  }
}

static void write_load(Splitter *s, const MachineOp *op, const Object *o, uint32_t at) {
  const Piece *piece = o->pieces;
  MachineFunction *f = s->f;
  while (piece->at != at) {
    piece++;
  }
  if (op->kind == ML_S8 || op->kind == ML_S16) {
    MachineOp *made =
        machine_op(f, MO_CONVERT, MT_I32, op->to, piece->reg, MACHINE_NONE);
    made->kind = op->kind == ML_S8 ? MV_S8 : MV_S16;
    made->result = MT_I32;
  } else if (op->kind == ML_U8 || op->kind == ML_U16) {
    uint32_t mask = machine_register(f, MT_I32);
    machine_op(f, MO_CONST, MT_I32, mask, MACHINE_NONE, MACHINE_NONE)->value =
        op->kind == ML_U8 ? 0xff : 0xffff;
    machine_op(f, MO_AND, MT_I32, op->to, piece->reg, mask);
  } else {
    copy(f, op->to, piece->reg);
  }
}

/* An object for the struct V on its way to or from a call, used by one call at a time.
 */
static uint32_t temporary(Splitter *s, const MachineValue *v) {
  MachineFunction *f = s->f;
  uint32_t k = 0, object;
  while (k < s->temporary_count &&
         (s->in_use >> k & 1 || s->temporaries[k][1] != v->size)) {
    k++;
  }
  if (k < s->temporary_count) {
    object = s->temporaries[k][0];
    s->in_use |= (uint64_t)1 << k;
  } else {
    object = machine_object(f, v->size, 8);
    f->objects[object].kept = 1;
    f->objects[object].passes = 1;
    if (k < sizeof s->temporaries / sizeof *s->temporaries) {
      s->temporaries[k][0] = object;
      s->temporaries[k][1] = v->size;
      s->temporary_count++;
      s->in_use |= (uint64_t)1 << k;
    }
  }
  if (v->alignment > f->objects[object].alignment) {
    f->objects[object].alignment = v->alignment;
  }
  uint32_t address = machine_register(f, MT_I64);
  machine_op(f, MO_STACK, MT_I64, address, object, MACHINE_NONE);
  return address;
}

static void write_call(Splitter *s, const MachineOp *op) {
  MachineFunction *f = s->f;
  uint32_t count = f->calls[op->b].count, first = f->calls[op->b].arguments, at;
  Range result = {0};
  s->in_use = 0;
  for (uint32_t k = 0; k < count; k++) {
    MachineValue v = f->arguments[first + k];
    Range from = {.size = v.size};
    from.object = is_struct(&v) ? split_at(s, v.reg, 0, v.size, &from.at) : NULL;
    if (from.object) {
      uint32_t address = temporary(s, &v);
      with_memory(s, &from, address, 1);
      f->arguments[first + k].reg = address;
    }
  }
  MachineValue v = f->calls[op->b].result;
  if (is_struct(&v) && (result.object = split_at(s, v.reg, 0, v.size, &at))) {
    result.at = at;
    result.size = v.size;
    v.reg = temporary(s, &v);
    f->calls[op->b].result.reg = v.reg;
  }
  *machine_op(f, op->op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = *op;
  if (result.object && !f->calls[op->b].never) {
    with_memory(s, &result, v.reg, 0);
  }
}

static void write_operation(Splitter *s, const MachineOp *op) {
  MachineFunction *f = s->f;
  Range to = {0}, from = {0};
  f->line = op->line;
  switch (op->op) {
  case MO_STACK:
  case MO_COPY:
  case MO_ADD: {
    uint32_t object = s->registers[op->to].object;
    if (object && s->objects[object - 1].split) {
      return;
    }
    break;
  }
  case MO_LOAD:
    to.object = split_at(s, op->a, op->value, load_size(op->kind), &to.at);
    if (to.object) {
      write_load(s, op, to.object, to.at);
      return;
    }
    break;
  case MO_STORE:
    to.object = split_at(s, op->a, op->value, store_size(op->kind), &to.at);
    if (to.object) {
      const Piece *piece = to.object->pieces;
      while (piece->at != to.at) {
        piece++;
      }
      copy(f, piece->reg, op->b);
      return;
    }
    break;
  case MO_MOVE:
  case MO_FILL:
    to.size = from.size = (uint64_t)op->value;
    to.object = split_at(s, op->a, 0, to.size, &to.at);
    if (op->op == MO_FILL) {
      if (to.object) {
        fill_object(s, &to, op->kind);
        return;
      }
      break;
    }
    from.object = split_at(s, op->b, 0, from.size, &from.at);
    if (to.object && from.object) {
      between_objects(s, &to, &from);
      return;
    }
    if (to.object || from.object) {
      with_memory(s, to.object ? &to : &from, to.object ? op->b : op->a, !to.object);
      return;
    }
    break;
  case MO_CALL:
  case MO_CALL_VALUE:
    write_call(s, op);
    return;
  case MO_RETURN:
    from.size = f->result.size;
    from.object =
        is_struct(&f->result) ? split_at(s, op->a, 0, from.size, &from.at) : NULL;
    if (from.object) {
      s->in_use = 0;
      uint32_t address = temporary(s, &f->result);
      with_memory(s, &from, address, 1);
      MachineOp *made =
          machine_op(f, MO_RETURN, op->type, MACHINE_NONE, address, op->b);
      made->line = op->line;
      return;
    }
    break;
  default:
    break;
  }
  *machine_op(f, op->op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = *op;
}

/* Leaves out the objects whose address nothing takes any more. */
static void remove_objects(MachineFunction *f) {
  uint32_t *numbers = zeroed(f->object_count, sizeof *numbers), count = 0;
  for (size_t i = 0; i < f->count; i++) {
    if (f->code[i].op == MO_STACK) {
      numbers[f->code[i].a] = 1;
    }
  }
  for (size_t i = 0; i < f->object_count; i++) {
    if (numbers[i]) {
      f->objects[count] = f->objects[i];
      numbers[i] = count++;
    }
  }
  f->object_count = count;
  for (size_t i = 0; i < f->count; i++) {
    if (f->code[i].op == MO_STACK) {
      f->code[i].a = numbers[f->code[i].a];
    }
  }
  free(numbers);
}

static void rewrite(Splitter *s) {
  MachineFunction *f = s->f;
  size_t count = f->count;
  MachineOp *old = f->code;
  uint32_t *new_place = zeroed(count + 1, sizeof *new_place);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (size_t i = 0; i < count; i++) {
    new_place[i] = (uint32_t)f->count;
    write_operation(s, old + i);
  }
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = new_place[f->labels[k]];
    }
  }
  free(new_place);
  free(old);
  remove_objects(f);
}

static int can_split(const MachineFunction *f) {
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0; /* C keeps what is in memory over a longjmp. */
    }
  }
  return f->object_count != 0;
}

void machine_objects(MachineUnit *u) {
  for (size_t i = 0; i < u->function_count; i++) {
    MachineFunction *f = u->functions[i];
    if (!can_split(f)) {
      continue;
    }
    Splitter s = {.f = f};
    s.objects = zeroed(f->object_count, sizeof *s.objects);
    s.registers = zeroed(f->register_count, sizeof *s.registers);
    find_addresses(&s);
    if (find_pieces(&s)) {
      give_registers(&s);
      rewrite(&s);
    }
    free(s.objects);
    free(s.registers);
  }
}
