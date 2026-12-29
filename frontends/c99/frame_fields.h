/* Keeps the fields of automatic records in registers.
 *
 * Every automatic object starts in the frame in linear memory. This pass follows the
 * addresses of those objects through the code of one function. An object stays in
 * memory when its address goes anywhere but to a load, a store or a copy of whole
 * fields. The fields of the others become registers, and the frame shrinks. A record
 * parameter belongs to the callee, so its fields are read once at the start.
 *
 * Included by lower.c. */

enum { FIELD_LIMIT = 16, FIELD_TOTAL = 1 << 14, ADDRESS_NONE = -1, ADDRESS_MIXED = -2 };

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

/* The object that a register points into, or one of the ADDRESS values. An object that
 * no path has reached yet has the number UINT32_MAX - 1 in OFFSET. */
typedef struct {
  int32_t object;
  uint32_t offset;
} CAddress;

enum { ADDRESS_UNSEEN = -3 };

typedef struct {
  Emit *e;
  CObject *objects;
  uint32_t object_count, field_count;
  uint32_t base; /* The registers that the function had. */
  const ZxInstruction *code;
  uint32_t length;
  uint32_t *candidate; /* Of each register, plus 1. */
  uint32_t candidates;
  unsigned char *mixed;     /* A register was read where paths disagree. */
  uint32_t *block, *starts; /* The block of an instruction that starts one, plus 1. */
  uint32_t blocks;
  CAddress *in, *now;
  int frame_read; /* The address of the frame itself is a value. */
} CFields;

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

static int64_t field_at(const CObject *o, uint32_t offset) {
  for (uint32_t i = 0; i < o->count; i++) {
    if (o->fields[i].offset == offset) {
      return i;
    }
  }
  return -1;
}

/* Whether no field lies partly inside SIZE bytes at OFFSET. */
static int whole_fields(const CObject *o, uint32_t offset, uint32_t size) {
  if (offset > o->size || size > o->size - offset) {
    return 0;
  }
  for (uint32_t i = 0; i < o->count; i++) {
    uint32_t from = o->fields[i].offset, to = from + field_width(o->fields[i].load);
    if (from < offset + size && to > offset && (from < offset || to > offset + size)) {
      return 0;
    }
  }
  return 1;
}

static int field_inside(const CField *f, uint32_t offset, uint32_t size) {
  return f->offset >= offset && f->offset - offset < size;
}

static CAddress address_of(const CFields *f, uint32_t reg) {
  if (reg == f->e->frame_reg) {
    return (CAddress){f->object_count && !f->objects[0].offset &&
                              f->objects[0].local < 0
                          ? 0
                          : ADDRESS_NONE,
                      0};
  }
  uint32_t c = f->candidate[reg];
  return c ? f->now[c - 1] : (CAddress){ADDRESS_NONE, 0};
}

/* The value of the constant in REG that a neighbouring instruction before I made. */
static int constant_before(const CFields *f, uint32_t i, uint32_t reg,
                           uint32_t *value) {
  for (uint32_t back = 1; back <= 4 && back <= i; back++) {
    const ZxInstruction *op = f->code + i - back;
    if (f->block[i - back + 1]) {
      return 0;
    }
    if (op->op == ZX_OP_TYPED_CONST && op->args[0] == reg) {
      *value = op->args[2];
      return op->args[1] == ZX01_I32;
    }
    if (op->args[0] == reg) {
      return 0;
    }
  }
  return 0;
}

static int64_t frame_object_at(const CFields *f, uint32_t offset) {
  uint32_t low = 0, high = f->object_count;
  while (low < high) {
    uint32_t middle = low + (high - low) / 2;
    const CObject *o = f->objects + middle;
    if (o->local >= 0 || o->offset > offset) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return low && offset - f->objects[low - 1].offset < f->objects[low - 1].size
             ? (int64_t)low - 1
             : -1;
}

/* Whether instruction I makes an address, and which. */
static int makes_address(const CFields *f, uint32_t i, CAddress *made) {
  const ZxInstruction *op = f->code + i;
  uint32_t value;
  if (op->op == ZX_OP_MOVE) {
    *made = address_of(f, op->args[1]);
    return made->object != ADDRESS_NONE;
  }
  if (op->op == ZX_OP_LOCAL_GET) {
    for (uint32_t k = f->object_count; k-- && f->objects[k].local >= 0;) {
      if (f->objects[k].local == op->args[1]) {
        *made = (CAddress){(int32_t)k, 0};
        return 1;
      }
    }
    return 0;
  }
  if (op->op != ZX_OP_TYPED || op->args[1] != ZX01_I32 || op->args[2] != ZX01_ADD ||
      !constant_before(f, i, op->args[4], &value)) {
    return 0;
  }
  if (op->args[3] == f->e->frame_reg) {
    int64_t object = frame_object_at(f, value);
    if (object < 0) {
      return 0;
    }
    *made = (CAddress){(int32_t)object, value - f->objects[object].offset};
    return 1;
  }
  *made = address_of(f, op->args[3]);
  made->offset += value;
  return made->object >= 0;
}

static int writes_first(uint32_t op) {
  switch (op) {
  case ZX_OP_LOCAL_SET:
  case ZX_OP_GLOBAL_SET:
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
  case ZX_OP_SET:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_LINE:
  case ZX_OP_CLEAR:
  case ZX_OP_THROW:
  case ZX_OP_TYPED_STORE:
    return 0;
  default:
    return 1;
  }
}

/* The first operand of OP that is a register it reads. The others before it are numbers
 * such as types, slots and functions. */
static uint32_t first_read(uint32_t op) {
  switch (op) {
  case ZX_OP_TYPED_CONVERT:
    return 4;
  case ZX_OP_TYPED_COMPARE:
    return 3;
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_GLOBAL_SET:
    return op == ZX_OP_GLOBAL_GET ? UINT32_MAX : 2;
  case ZX_OP_TYPED_UNBOX:
  case ZX_OP_DIRECT:
  case ZX_OP_CLOSURE:
    return 2;
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_STRING:
  case ZX_OP_BUILTIN:
  case ZX_OP_SERVICE:
  case ZX_OP_VALUE_SERVICE:
  case ZX_OP_NATIVE:
    return UINT32_MAX;
  case ZX_OP_UNARY:
  case ZX_OP_ARITH:
    return 2;
  default:
    return (uint32_t)writes_first(op);
  }
}

/* Whether operand K numbers a text or a function of the program. Another program gives
 * the same code other numbers, so these must never decide what a function becomes:
 * images that share a file compare their copies of it. */
static int program_number(uint32_t op, uint32_t k) {
  switch (op) {
  case ZX_OP_OBJECT:
    return k % 2 == 1;
  case ZX_OP_METHOD:
    return k == 2;
  case ZX_OP_UNARY: /* The function that converts other values. */
    return k == 3;
  case ZX_OP_ARITH:
    return k == 4;
  default:
    return 0;
  }
}

/* The address in REG goes somewhere that this pass does not follow. */
static void lose_address(CFields *f, uint32_t reg) {
  if (reg == f->e->frame_reg) {
    f->frame_read = 1;
  }
  CAddress a = address_of(f, reg);
  if (a.object >= 0) {
    f->objects[a.object].memory = 1;
  } else if (a.object == ADDRESS_MIXED) {
    f->mixed[f->candidate[reg] - 1] = 1;
  }
}

static void check_access(CFields *f, uint32_t reg, uint32_t kind, int store) {
  CAddress a = address_of(f, reg);
  if (a.object < 0) {
    lose_address(f, reg);
    return;
  }
  CObject *o = f->objects + a.object;
  int64_t field = field_at(o, a.offset);
  if (field < 0 || (store ? field_store(o->fields[field].load) != kind
                          : o->fields[field].load != kind)) {
    o->memory = 1;
  }
}

/* A copy of SIZE bytes has to move whole fields, and the same ones on both sides. */
static void check_copy(CFields *f, uint32_t i) {
  const uint32_t *a = f->code[i].args;
  CAddress to = address_of(f, a[2]), from = address_of(f, a[3]);
  uint32_t size;
  if (!constant_before(f, i, a[4], &size)) {
    lose_address(f, a[2]);
    lose_address(f, a[3]);
    return;
  }
  CObject *left = to.object >= 0 ? f->objects + to.object : NULL;
  CObject *right = from.object >= 0 ? f->objects + from.object : NULL;
  if (left && !whole_fields(left, to.offset, size)) {
    left->memory = 1;
  }
  if (right && !whole_fields(right, from.offset, size)) {
    right->memory = 1;
  }
  if (!left) {
    lose_address(f, a[2]);
  }
  if (!right) {
    lose_address(f, a[3]);
  }
  if (!left || !right || left->memory || right->memory) {
    return;
  }
  if (left == right) {
    left->memory |= to.offset != from.offset;
    return;
  }
  uint32_t inside = 0;
  for (uint32_t k = 0; k < left->count; k++) {
    if (field_inside(left->fields + k, to.offset, size)) {
      int64_t field = field_at(right, left->fields[k].offset - to.offset + from.offset);
      if (field < 0 || right->fields[field].load != left->fields[k].load) {
        right->memory = 1;
        return;
      }
      inside++;
    }
  }
  for (uint32_t k = 0; k < right->count; k++) {
    inside -= (uint32_t)field_inside(right->fields + k, from.offset, size);
  }
  right->memory |= inside != 0;
}

/* The object that call I receives its result in, or -1. */
static int64_t received_object(const CFields *f, uint32_t i) {
  const ZxInstruction *op = f->code + i;
  if (op->op != ZX_OP_DIRECT || op->count < 3) {
    return -1;
  }
  const CWords *calls = &f->e->record_calls;
  size_t low = 0, high = calls->count / 2;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (calls->data[2 * middle] < i) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  if (low == calls->count / 2 || calls->data[2 * low] != i) {
    return -1;
  }
  CAddress a = address_of(f, op->args[2]);
  return a.object >= 0 && !a.offset && f->objects[a.object].local < 0 &&
                 f->objects[a.object].size == calls->data[2 * low + 1]
             ? a.object
             : -1;
}

static int constant_fill(const CFields *f, uint32_t i, uint32_t *size) {
  const uint32_t *a = f->code[i].args;
  uint32_t byte;
  return constant_before(f, i, a[3], &byte) && !byte &&
         constant_before(f, i, a[4], size);
}

static void check_instruction(CFields *f, uint32_t i) {
  const ZxInstruction *op = f->code + i;
  const uint32_t *a = op->args;
  CAddress made;
  switch (op->op) {
  case ZX_OP_TYPED_LOAD:
    check_access(f, a[2], a[1], 0);
    return;
  case ZX_OP_TYPED_STORE:
    check_access(f, a[1], a[0], 1);
    lose_address(f, a[2]);
    return;
  case ZX_OP_TYPED_MEMORY: {
    uint32_t size;
    if (a[1] == ZX_MEMORY_COPY) {
      check_copy(f, i);
      return;
    }
    if (a[1] == ZX_MEMORY_FILL && constant_fill(f, i, &size)) {
      CAddress at = address_of(f, a[2]);
      if (at.object >= 0 && whole_fields(f->objects + at.object, at.offset, size)) {
        return;
      }
    }
    for (int k = 2; k < 5; k++) {
      lose_address(f, a[k]);
    }
    return;
  }
  case ZX_OP_MOVE:
  case ZX_OP_TYPED:
    if (makes_address(f, i, &made)) {
      if (made.object == ADDRESS_MIXED) {
        lose_address(f, a[1]);
      }
      return;
    }
    if (op->op == ZX_OP_MOVE) {
      return;
    }
    lose_address(f, a[3]);
    lose_address(f, a[4]);
    return;
  case ZX_OP_JUMP:
  case ZX_OP_CLEAR:
  case ZX_OP_LINE:
  case ZX_OP_LOCAL_GET:
  case ZX_OP_TYPED_CONST:
    return;
  case ZX_OP_BRANCH:
    lose_address(f, a[0]);
    return;
  default: {
    int64_t received = received_object(f, i);
    /* An operand can still be a number of the function itself that equals a register.
     * That only keeps an object in memory, in every program alike. */
    for (uint32_t k = first_read(op->op); k < op->count; k++) {
      if (a[k] < f->base && !(received >= 0 && k == 2) && !program_number(op->op, k)) {
        lose_address(f, a[k]);
      }
    }
    if (received >= 0) {
      f->objects[received].received = 1;
    }
  }
  }
}

static void follow_instruction(CFields *f, uint32_t i) {
  const ZxInstruction *op = f->code + i;
  CAddress made = {ADDRESS_NONE, 0};
  if (op->op == ZX_OP_CLEAR) {
    for (uint32_t k = 0; k < op->args[1] && op->args[0] + k < f->base; k++) {
      uint32_t c = f->candidate[op->args[0] + k];
      if (c) {
        f->now[c - 1] = made;
      }
    }
  } else if (op->count && writes_first(op->op) && f->candidate[op->args[0]]) {
    if (!makes_address(f, i, &made)) {
      made = (CAddress){ADDRESS_NONE, 0};
    }
    f->now[f->candidate[op->args[0]] - 1] = made;
  }
}

/* Registers that can hold an address of an object. */
static void find_candidates(CFields *f) {
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t i = 0; i < f->length; i++) {
      const ZxInstruction *op = f->code + i;
      uint32_t source = op->op == ZX_OP_MOVE    ? op->args[1]
                        : op->op == ZX_OP_TYPED ? op->args[3]
                                                : UINT32_MAX;
      int found = source != UINT32_MAX &&
                  (source == f->e->frame_reg || f->candidate[source]) &&
                  (op->op == ZX_OP_MOVE || op->args[2] == ZX01_ADD);
      for (uint32_t k = f->object_count;
           op->op == ZX_OP_LOCAL_GET && k-- && f->objects[k].local >= 0;) {
        found |= f->objects[k].local == op->args[1];
      }
      if (found && !f->candidate[op->args[0]]) {
        f->candidate[op->args[0]] = ++f->candidates;
        changed = 1;
      }
    }
  }
}

static void find_blocks(CFields *f) {
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      f->block[op->args[op->op == ZX_OP_BRANCH]] = 1;
      f->block[i + 1] = 1;
    } else if (op->op == ZX_OP_RETURN || op->op == ZX_OP_THROW) {
      f->block[i + 1] = 1;
    }
  }
  f->block[0] = 1;
  f->starts = resize_array(NULL, (size_t)f->length + 1, sizeof *f->starts);
  for (uint32_t i = 0; i < f->length; i++) {
    if (f->block[i]) {
      f->starts[f->blocks++] = i;
      f->block[i] = f->blocks;
    }
  }
  f->starts[f->blocks] = f->length;
}

/* The blocks that follow block B. */
static int next_blocks(const CFields *f, uint32_t b, uint32_t next[2]) {
  uint32_t end = f->starts[b + 1];
  const ZxInstruction *last = f->code + end - 1;
  int count = 0;
  if (last->op == ZX_OP_JUMP || last->op == ZX_OP_BRANCH) {
    next[count++] = f->block[last->args[last->op == ZX_OP_BRANCH]] - 1;
  }
  if (last->op != ZX_OP_JUMP && last->op != ZX_OP_RETURN && last->op != ZX_OP_THROW &&
      end < f->length) {
    next[count++] = b + 1;
  }
  return count;
}

static int join_addresses(CFields *f, CAddress *into) {
  int changed = 0;
  for (uint32_t c = 0; c < f->candidates; c++) {
    CAddress a = f->now[c], *b = into + c;
    if (b->object == ADDRESS_UNSEEN) {
      *b = a;
      changed = 1;
    } else if (b->object != ADDRESS_MIXED &&
               (a.object != b->object || (a.object >= 0 && a.offset != b->offset))) {
      *b = (CAddress){ADDRESS_MIXED, 0};
      changed = 1;
    }
  }
  return changed;
}

static CAddress *block_addresses(const CFields *f, uint32_t b) {
  return f->in + (size_t)b * f->candidates;
}

static int reached_block(const CFields *f, uint32_t b) {
  return !f->candidates || block_addresses(f, b)->object != ADDRESS_UNSEEN;
}

static void enter_block(CFields *f, uint32_t b) {
  if (f->candidates) {
    memcpy(f->now, block_addresses(f, b), f->candidates * sizeof *f->now);
  }
}

static void find_addresses(CFields *f) {
  size_t cells = (size_t)f->blocks * f->candidates;
  for (size_t i = 0; i < cells; i++) {
    f->in[i].object = ADDRESS_UNSEEN;
  }
  for (uint32_t c = 0; c < f->candidates; c++) {
    f->in[c] = (CAddress){ADDRESS_NONE, 0};
  }
  uint32_t *work = resize_array(NULL, f->blocks, sizeof *work), waiting = 1;
  unsigned char *queued = calloc(f->blocks, 1);
  if (!queued) {
    zx_error("out of memory");
  }
  work[0] = 0;
  while (waiting) {
    uint32_t b = work[--waiting], next[2];
    queued[b] = 0;
    enter_block(f, b);
    for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
      follow_instruction(f, i);
    }
    for (int k = next_blocks(f, b, next); k--;) {
      if (join_addresses(f, block_addresses(f, next[k])) && !queued[next[k]]) {
        queued[next[k]] = 1;
        work[waiting++] = next[k];
      }
    }
  }
  free(queued);
  free(work);
}

/* Decides which objects stay in memory. A copy can force its other side there, so this
 * repeats until nothing changes. */
static void check_objects(CFields *f) {
  for (uint32_t before = UINT32_MAX, memory = 0; memory != before;) {
    before = memory;
    for (uint32_t b = 0; b < f->blocks; b++) {
      if (!reached_block(f, b)) {
        continue;
      }
      enter_block(f, b);
      for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
        CAddress made;
        check_instruction(f, i);
        /* The address in a register that is read where paths disagree. */
        if (f->code[i].count && writes_first(f->code[i].op) &&
            f->candidate[f->code[i].args[0]] &&
            f->mixed[f->candidate[f->code[i].args[0]] - 1] &&
            makes_address(f, i, &made)) {
          if (made.object >= 0) {
            f->objects[made.object].memory = 1;
          } else {
            lose_address(f, f->code[i].args[1]);
          }
        }
        follow_instruction(f, i);
      }
    }
    memory = 0;
    for (uint32_t k = 0; k < f->object_count; k++) {
      memory += (uint32_t)f->objects[k].memory;
    }
    for (uint32_t c = 0; c < f->candidates; c++) {
      memory += f->mixed[c];
    }
  }
}

static uint32_t field_register(const CFields *f, const CObject *o, uint32_t field) {
  return f->base + o->first + field;
}

static CObject *split_object(CFields *f, uint32_t reg, uint32_t *offset) {
  CAddress a = address_of(f, reg);
  if (a.object < 0 || f->objects[a.object].memory) {
    return NULL;
  }
  *offset = a.offset;
  return f->objects + a.object;
}

/* The fields that instruction I reads and writes, in the bits of the whole function. */
typedef void FieldUse(void *context, uint32_t field, int write);

static void range_uses(const CObject *o, uint32_t offset, uint32_t size, int write,
                       FieldUse *use, void *context) {
  for (uint32_t k = 0; k < o->count; k++) {
    if (field_inside(o->fields + k, offset, size)) {
      use(context, o->first + k, write);
    }
  }
}

static void instruction_uses(CFields *f, uint32_t i, FieldUse *use, void *context) {
  const ZxInstruction *op = f->code + i;
  const uint32_t *a = op->args;
  uint32_t offset, size;
  CObject *o;
  if (op->op == ZX_OP_TYPED_LOAD && (o = split_object(f, a[2], &offset))) {
    use(context, o->first + (uint32_t)field_at(o, offset), 0);
  } else if (op->op == ZX_OP_TYPED_STORE && (o = split_object(f, a[1], &offset))) {
    use(context, o->first + (uint32_t)field_at(o, offset), 1);
  } else if (op->op == ZX_OP_TYPED_MEMORY && a[1] == ZX_MEMORY_COPY) {
    if ((o = split_object(f, a[3], &offset)) && constant_before(f, i, a[4], &size)) {
      range_uses(o, offset, size, 0, use, context);
    }
    if ((o = split_object(f, a[2], &offset)) && constant_before(f, i, a[4], &size)) {
      range_uses(o, offset, size, 1, use, context);
    }
  } else if (op->op == ZX_OP_TYPED_MEMORY && a[1] == ZX_MEMORY_FILL) {
    if ((o = split_object(f, a[2], &offset)) && constant_before(f, i, a[4], &size)) {
      range_uses(o, offset, size, 1, use, context);
    }
  } else {
    int64_t received = received_object(f, i);
    if (received >= 0 && !f->objects[received].memory) {
      range_uses(f->objects + received, 0, UINT32_MAX, 1, use, context);
    }
  }
}

typedef struct {
  uint64_t *set;
  unsigned char *early;
} CWritten;

static void note_use(void *context, uint32_t field, int write) {
  CWritten *w = context;
  uint64_t bit = (uint64_t)1 << (field & 63);
  if (write) {
    w->set[field / 64] |= bit;
  } else if (w->early && !(w->set[field / 64] & bit)) {
    w->early[field] = 1;
  }
}

/* The fields that some path reads before it writes them. They start at zero, as the
 * frame does. */
static unsigned char *find_early_reads(CFields *f) {
  size_t words = f->field_count / 64 + 1;
  uint64_t *in = resize_array(NULL, f->blocks * words, sizeof *in);
  uint64_t *set = resize_array(NULL, words, sizeof *set);
  unsigned char *early = calloc((size_t)f->field_count + 1, 1);
  if (!early) {
    zx_error("out of memory");
  }
  memset(in, 255, f->blocks * words * sizeof *in);
  memset(in, 0, words * sizeof *in);
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t b = 0; b < f->blocks; b++) {
      if (!reached_block(f, b)) {
        continue;
      }
      uint32_t next[2];
      enter_block(f, b);
      memcpy(set, in + b * words, words * sizeof *set);
      for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
        instruction_uses(f, i, note_use, &(CWritten){set, NULL});
        follow_instruction(f, i);
      }
      for (int k = next_blocks(f, b, next); k--;) {
        for (size_t w = 0; w < words; w++) {
          uint64_t *to = in + next[k] * words + w;
          changed |= (*to & ~set[w]) != 0;
          *to &= set[w];
        }
      }
    }
  }
  for (uint32_t b = 0; b < f->blocks; b++) {
    if (reached_block(f, b)) {
      enter_block(f, b);
      memcpy(set, in + b * words, words * sizeof *set);
      for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
        instruction_uses(f, i, note_use, &(CWritten){set, early});
        follow_instruction(f, i);
      }
    }
  }
  free(in);
  free(set);
  return early;
}

/* The value that a memory cell of the field's type keeps of REG. */
static uint32_t field_value(Emit *e, uint32_t load, uint32_t reg) {
  switch (load) {
  case ZX_LOAD_U8:
  case ZX_LOAD_U16:
    return typed_op(e, ZX01_I32, ZX01_BAND, reg,
                    linear_word_const(e, load == ZX_LOAD_U8 ? 255 : 65535));
  case ZX_LOAD_S8:
  case ZX_LOAD_S16: {
    uint32_t bits = linear_word_const(e, load == ZX_LOAD_S8 ? 24 : 16);
    return typed_op(e, ZX01_I32, ZX01_ASHR, typed_op(e, ZX01_I32, ZX01_SHL, reg, bits),
                    bits);
  }
  default:
    return reg;
  }
}

static uint32_t frame_address(Emit *e, uint32_t offset) {
  return linear_offset(e, e->frame_reg, offset);
}

static void load_fields(CFields *f, const CObject *o, uint32_t offset, uint32_t size,
                        uint32_t from) {
  for (uint32_t k = 0; k < o->count; k++) {
    if (field_inside(o->fields + k, offset, size)) {
      uint32_t at = linear_offset(f->e, from, o->fields[k].offset - offset);
      EMIT(f->e, TYPED_LOAD, field_register(f, o, k), o->fields[k].load, at);
    }
  }
}

static void rewrite_copy(CFields *f, uint32_t i, uint32_t size) {
  Emit *e = f->e;
  const uint32_t *a = f->code[i].args;
  uint32_t to = 0, from = 0;
  CObject *left = split_object(f, a[2], &to), *right = split_object(f, a[3], &from);
  if (!right) {
    load_fields(f, left, to, size, a[3]);
    return;
  }
  for (uint32_t k = 0; k < right->count; k++) {
    const CField *field = right->fields + k;
    if (!field_inside(field, from, size)) {
      continue;
    }
    uint32_t value = field_register(f, right, k), at = field->offset - from;
    if (left) {
      move(e, field_register(f, left, (uint32_t)field_at(left, to + at)), value);
    } else {
      EMIT(e, TYPED_STORE, field_store(field->load), linear_offset(e, a[2], at), value);
    }
  }
}

/* Whether instruction I only makes a constant for the next one, which goes away. */
static int spare_constant(CFields *f, uint32_t i) {
  if (f->code[i].op != ZX_OP_TYPED_CONST || i + 1 == f->length || f->block[i + 1]) {
    return 0;
  }
  const ZxInstruction *next = f->code + i + 1;
  CAddress made;
  return next->op == ZX_OP_TYPED && next->args[4] == f->code[i].args[0] &&
         makes_address(f, i + 1, &made) && made.object >= 0 &&
         (!f->objects[made.object].memory || next->args[3] == f->e->frame_reg);
}

static void rewrite_instruction(CFields *f, uint32_t i) {
  Emit *e = f->e;
  const ZxInstruction *op = f->code + i;
  const uint32_t *a = op->args;
  uint32_t offset, size;
  CObject *o;
  CAddress made;
  switch (op->op) {
  case ZX_OP_TYPED_CONST:
    if (spare_constant(f, i)) {
      return;
    }
    break;
  case ZX_OP_MOVE:
  case ZX_OP_TYPED:
  case ZX_OP_LOCAL_GET:
    if (makes_address(f, i, &made) && made.object >= 0) {
      o = f->objects + made.object;
      if (!o->memory) {
        return;
      }
      if (op->op == ZX_OP_TYPED && a[3] == e->frame_reg) {
        EMIT(e, TYPED, a[0], ZX01_I32, ZX01_ADD, e->frame_reg,
             linear_word_const(e, o->placed + made.offset));
        return;
      }
    }
    break;
  case ZX_OP_TYPED_LOAD:
    if ((o = split_object(f, a[2], &offset))) {
      move(e, a[0], field_register(f, o, (uint32_t)field_at(o, offset)));
      return;
    }
    break;
  case ZX_OP_TYPED_STORE:
    if ((o = split_object(f, a[1], &offset))) {
      uint32_t field = (uint32_t)field_at(o, offset);
      move(e, field_register(f, o, field), field_value(e, o->fields[field].load, a[2]));
      return;
    }
    break;
  case ZX_OP_TYPED_MEMORY:
    if (a[1] == ZX_MEMORY_COPY &&
        (split_object(f, a[2], &offset) || split_object(f, a[3], &offset)) &&
        constant_before(f, i, a[4], &size)) {
      rewrite_copy(f, i, size);
      return;
    }
    if (a[1] == ZX_MEMORY_FILL && (o = split_object(f, a[2], &offset)) &&
        constant_before(f, i, a[4], &size)) {
      for (uint32_t k = 0; k < o->count; k++) {
        if (field_inside(o->fields + k, offset, size)) {
          EMIT(e, TYPED_CONST, field_register(f, o, k), field_type(o->fields[k].load),
               0, 0);
        }
      }
      return;
    }
    break;
  default: {
    int64_t received = received_object(f, i);
    if (received >= 0 && !f->objects[received].memory) {
      o = f->objects + received;
      uint32_t at = frame_address(e, o->placed);
      uint32_t call = emit_words(e, op->op, a, op->count);
      e->out->code[call].args[2] = at;
      load_fields(f, o, 0, UINT32_MAX, at);
      return;
    }
  }
  }
  emit_words(e, op->op, a, op->count);
}

static void rewrite_function(CFields *f, const unsigned char *early) {
  Emit *e = f->e;
  ZxFunction *out = e->out;
  ZxInstruction *body = out->code;
  uint32_t *lines = out->code_lines, length = f->length;
  uint32_t *map = resize_array(NULL, (size_t)length + 1, sizeof *map);
  out->code = NULL;
  out->code_lines = NULL;
  out->length = 0;
  e->code = (CodeBuffer){0};
  /* Field registers follow the old ones, and scratch registers follow those. */
  uint32_t scratch = f->base + f->field_count;
  e->registers = e->peak = scratch;
  for (uint32_t k = 0; k < f->object_count; k++) {
    const CObject *o = f->objects + k;
    if (o->memory) {
      continue;
    }
    if (o->local >= 0) {
      load_fields(f, o, 0, UINT32_MAX, TEMP(e, LOCAL_GET, (uint32_t)o->local));
      continue;
    }
    for (uint32_t j = 0; j < o->count; j++) {
      if (early[o->first + j]) {
        EMIT(e, TYPED_CONST, field_register(f, o, j), field_type(o->fields[j].load), 0,
             0);
      }
    }
  }
  for (uint32_t b = 0; b < f->blocks; b++) {
    if (!reached_block(f, b)) {
      for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
        map[i] = here(e);
      }
      continue;
    }
    enter_block(f, b);
    for (uint32_t i = f->starts[b]; i < f->starts[b + 1]; i++) {
      map[i] = here(e);
      e->code.line = lines ? lines[i] : 0;
      e->registers = scratch;
      rewrite_instruction(f, i);
      follow_instruction(f, i);
    }
  }
  map[length] = here(e);
  for (uint32_t i = 0; i < out->length; i++) {
    ZxInstruction *op = out->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      op->args[op->op == ZX_OP_BRANCH] = map[op->args[op->op == ZX_OP_BRANCH]];
    }
  }
  for (SourceInitializer *span = e->module->initializers; span; span = span->next) {
    if (span->function == e->index) {
      span->first = map[span->first];
      span->end = map[span->end];
    }
  }
  e->registers = e->peak;
  free(map);
  free(body);
  free(lines);
}

static uint32_t place_objects(CFields *f) {
  uint32_t end = 0;
  for (uint32_t k = 0; k < f->object_count; k++) {
    CObject *o = f->objects + k;
    if (o->local < 0 && (o->memory || o->received)) {
      /* Offsets keep their alignment, which is at most 16. */
      o->placed = ((end + 15) & ~15u) + (o->offset & 15);
      if (o->placed >= end + 16) {
        o->placed -= 16;
      }
      end = o->placed + (o->size ? o->size : 1);
    }
  }
  return end;
}

static void keep_fields_in_registers(Emit *e) {
  size_t count = e->objects.count / 3;
  C99 *unit = e->m->alt_unit;
  if (!count || e->m->view_unit || e->m->page_unit || unit || !e->out->length) {
    return;
  }
  CFields f = {.e = e, .base = e->peak, .code = e->out->code, .length = e->out->length};
  f.objects = calloc(count, sizeof *f.objects);
  f.candidate = calloc((size_t)e->peak + 1, sizeof *f.candidate);
  f.block = calloc((size_t)f.length + 1, sizeof *f.block);
  if (!f.objects || !f.candidate || !f.block) {
    zx_error("out of memory");
  }
  /* The objects of the frame come first, in the order of their offsets. */
  int useful = 0;
  for (int parameters = 0; parameters < 2; parameters++) {
    for (size_t i = 0; i < count; i++) {
      const uint32_t *entry = e->objects.data + 3 * i;
      if ((entry[2] != 0) != parameters) {
        continue;
      }
      CObject *o = f.objects + f.object_count++;
      *o = (CObject){
          .offset = entry[0], .size = entry[1], .local = (int64_t)entry[2] - 1};
      o->memory = !object_fields(e, o, e->object_types[i], 0) || !o->count;
      useful |= !o->memory;
    }
  }
  if (useful) {
    find_blocks(&f);
    find_candidates(&f);
  }
  size_t cells = (size_t)f.blocks * f.candidates;
  if (useful && f.candidates && cells < (1u << 24)) {
    f.mixed = calloc(f.candidates, 1);
    f.in = resize_array(NULL, cells, sizeof *f.in);
    f.now = resize_array(NULL, f.candidates, sizeof *f.now);
    if (!f.mixed) {
      zx_error("out of memory");
    }
    find_addresses(&f);
    check_objects(&f);
    for (uint32_t k = 0; k < f.object_count; k++) {
      CObject *o = f.objects + k;
      if (!o->memory && f.field_count + o->count > FIELD_TOTAL) {
        f.field_count = 0;
        break;
      }
      if (!o->memory) {
        o->first = f.field_count;
        f.field_count += o->count;
      }
    }
    if (f.field_count) {
      uint32_t bytes = place_objects(&f);
      unsigned char *early = find_early_reads(&f);
      rewrite_function(&f, early);
      e->frame_bytes = bytes ? bytes : (size_t)f.frame_read;
      free(early);
    }
  }
  free(f.objects);
  free(f.candidate);
  free(f.block);
  free(f.starts);
  free(f.mixed);
  free(f.in);
  free(f.now);
}
