/* Machine code, here for functions whose values are all numbers. Read as C99 and as GLSL.
 *
 * These run over all items, in this order:
 *   x86_mark    finds jump targets, loops and the writers of each register,
 *   x86_use     finds out which results have to be kept, and how often each is read,
 *   x86_home    gives the values of a function that are read most a host register,
 *   x86_item    writes an item: first only to count its bytes, at last for good,
 *   x86_shrink  between the two, makes jumps short whose target is near.
 *
 * A value lives in the frame at [rsp + 8 * (out + register)], or for the whole function
 * in the host register that x86_home gave it, its home. An operation leaves its result in
 * the home, or in rax or xmm0, where the next operation finds it. The result goes to the
 * frame only when a later operation needs it there.
 *
 * Compiled functions keep rbx the runtime's linear memory, r14 its first byte, r15 how
 * many more calls may nest. They pass arguments on the stack and preserve rbp, r12 and
 * r13. rax, rcx, rdx and xmm0 to xmm3 are free within an item. */

#include "x86_encode.glsl"

/* Where an operand is: a host register, or one of these with a number. */
#define AT_FRAME 0x80000000u /* a register of the function, in the frame */
#define AT_CONST 0x40000000u /* the item that has the constant */
#define AT_KEPT 0x20000000u  /* a place in the frame, in bytes */
#define AT_MASK 0xe0000000u

uint item_at;    /* the item being written, */
uint item_first; /* its first word, */
uint item_of;    /* and its function. */
uint item_base;
uint at[3]; /* where X, Y and Z are, if they are registers */
uint flags; /* the comparison whose flags this item reads, or NO_ITEM */
uint saving;

#define ITEM(field) items[item_first + field]
#define KIND_OF(i) (items[(i)*ITEM_WORDS] & 255u)
#define TYPE_OF(i) ((items[(i)*ITEM_WORDS] >> ITEM_TYPE_SHIFT) & 7u)
#define RESULT_OF(i) ((items[(i)*ITEM_WORDS] >> ITEM_RESULT_SHIFT) & 7u)
#define DETAIL_OF(i) (items[(i)*ITEM_WORDS] >> ITEM_DETAIL_SHIFT)
#define FUNCTION_FIELD(f, field) functions[(f)*FUNCTION_WORDS + field]
#define IS_DYNAMIC(i) (KIND_OF(i) >= KIND_START)
#define FACT(f, field) facts[(f)*FACT_WORDS + field]

bool is_float(uint type) { return type >= TYPE_F32; }

/* 1 for values of 64 bits. */
uint wide_of(uint type) { return type == TYPE_I64 || type == TYPE_F64 ? 1u : 0u; }

void start_item(uint i) {
  item_at = i;
  item_first = i * ITEM_WORDS;
  item_of = ITEM(ITEM_FUNCTION);
  item_base = FUNCTION_FIELD(item_of, FUNCTION_BASE);
}

/* ---------- operands ---------- */

bool value_near; /* The operand is the result of the operation before, still in place. */

/* The item whose result register R has at item I, if that is certain. */
uint find_writer(uint i, uint r) {
  uint j = i;
  value_near = true;
  for (uint n = 0u; n < 24u && labels[j] == 0u; n++) {
    j--;
    uint kind = KIND_OF(j);
    if (kind == KIND_HEAD) {
      break;
    }
    if (items[j * ITEM_WORDS + ITEM_TO] == r) {
      return j;
    }
    /* These leave rax, xmm0 and the flags alone. */
    if (kind != KIND_CONST && kind != KIND_PASS && kind != KIND_STORE &&
        kind != KIND_GLOBAL_SET) {
      value_near = false;
    }
  }
  value_near = false;
  uint first = 2u * (item_base + r);
  return writers[first] == 1u ? writers[first + 1u] : NO_ITEM;
}

bool has_operand(uint k) {
  return ((ITEM(ITEM_KIND) >> (ITEM_OPERANDS_SHIFT + k)) & 1u) != 0u;
}

uint operand_type(uint k) {
  uint kind = KIND_OF(item_at);
  if (kind == KIND_SELECT && k > 0u) {
    return RESULT_OF(item_at);
  }
  return kind == KIND_STORE && k == 0u ? TYPE_I32 : TYPE_OF(item_at);
}

/* Equality of floats is in two flags, which one conditional move cannot read. */
bool in_two_flags(uint j) { return is_float(TYPE_OF(j)) && DETAIL_OF(j) < 2u; }

/* Whether this item can read the flags of J, the item before, instead of its value. */
bool takes_flags(uint j) {
  uint kind = KIND_OF(item_at);
  return KIND_OF(j) == KIND_COMPARE &&
         (kind == KIND_BRANCH || (kind == KIND_SELECT && !in_two_flags(j)));
}

/* What an operation in a loop counts more than one outside. */
uint loop_weight(uint i) {
  uint depth = depths[i + 1u];
  return depth == 0u ? 1u : depth == 1u ? 8u : depth == 2u ? 64u : 512u;
}

void x86_use(uint i) {
  if (IS_DYNAMIC(i)) {
    return;
  }
  start_item(i);
  uint weight = loop_weight(i);
  if (((ITEM(ITEM_KIND) >> ITEM_CALLS_SHIFT) & 1u) != 0u) {
    atomicAdd(facts[item_of * FACT_WORDS + FACT_COST], weight);
  }
  for (uint k = 0u; k < 3u; k++) {
    if (!has_operand(k)) {
      continue;
    }
    uint r = ITEM(ITEM_X + k), type = operand_type(k);
    uint j = find_writer(i, r);
    if (j != NO_ITEM && KIND_OF(j) == KIND_CONST) {
      continue;
    }
    if (j != NO_ITEM && value_near) {
      atomicOr(needs[j], k == 0u && takes_flags(j) ? NEED_FLAGS : NEED_VALUE);
      continue;
    }
    if (j != NO_ITEM) {
      atomicOr(needs[j], NEED_FRAME);
    } else {
      atomicOr(register_needs[item_base + r], 1u << type);
    }
    atomicAdd(uses[2u * (item_base + r) + (is_float(type) ? 1u : 0u)], weight);
  }
}

/* Whether the result of item J goes to its home or the frame. */
bool is_kept(uint j) {
  uint r = items[j * ITEM_WORDS + ITEM_TO];
  return (needs[j] & NEED_FRAME) != 0u ||
         (register_needs[item_base + r] & (1u << RESULT_OF(j))) != 0u;
}

uint home_of(uint r, uint type) {
  return homes[2u * (item_base + r) + (is_float(type) ? 1u : 0u)];
}

/* The host register that has the result of item J after it. */
uint landing(uint j) {
  uint r = items[j * ITEM_WORDS + ITEM_TO], next = j + 1u;
  if (!is_kept(j)) {
    /* A value that is only copied goes to where the copy lives. */
    if (KIND_OF(next) != KIND_MOVE || items[next * ITEM_WORDS + ITEM_X] != r ||
        labels[next] != 0u || !is_kept(next)) {
      return RAX;
    }
    r = items[next * ITEM_WORDS + ITEM_TO];
  }
  uint home = home_of(r, RESULT_OF(j));
  return home == NO_REGISTER ? RAX : home;
}

/* Whether the flags after comparison J still tell its result. Turning equality of
 * floats into a value changes them. */
bool has_flags(uint j) {
  return !(in_two_flags(j) && ((needs[j] & NEED_VALUE) != 0u || is_kept(j)));
}

void find_operands() {
  flags = NO_ITEM;
  for (uint k = 0u; k < 3u; k++) {
    if (!has_operand(k)) {
      continue;
    }
    uint r = ITEM(ITEM_X + k);
    uint j = find_writer(item_at, r);
    if (j != NO_ITEM && KIND_OF(j) == KIND_CONST) {
      at[k] = AT_CONST | j;
    } else if (j != NO_ITEM && value_near) {
      at[k] = landing(j);
      if (k == 0u && takes_flags(j) && has_flags(j)) {
        flags = j;
      }
    } else {
      uint home = home_of(r, operand_type(k));
      at[k] = home == NO_REGISTER ? AT_FRAME | r : home;
    }
  }
}

uint const_low(uint x) { return items[(x & ~AT_MASK) * ITEM_WORDS + ITEM_X]; }

uint const_high(uint x) { return items[(x & ~AT_MASK) * ITEM_WORDS + ITEM_Y]; }

bool is_const(uint x) { return (x & AT_MASK) == AT_CONST; }

bool is_register(uint x) { return (x & AT_MASK) == 0u; }

/* A constant that an instruction takes as 32 bits with a sign. */
bool is_short(uint x, uint wide) {
  return is_const(x) && (wide == 0u || const_high(x) == 0u - (const_low(x) >> 31));
}

/* ---------- moving values ---------- */

/* An instruction whose second operand is at X. */
void put_at(uint prefix, uint wide, uint op, uint reg, uint x) {
  if (is_register(x)) {
    put_rr(prefix, wide, op, reg, x);
  } else if (is_const(x)) {
    put_place(prefix, op, reg,
              data_base + items[(x & ~AT_MASK) * ITEM_WORDS + ITEM_DATA]);
  } else {
    uint offset = x & ~AT_MASK;
    if ((x & AT_MASK) == AT_FRAME) {
      offset = 8u * (FUNCTION_FIELD(item_of, FUNCTION_OUT) + offset);
    }
    put_stack(prefix, wide, op, reg, offset);
  }
}

/* Loads an integer or bool. The flags stay. */
void get(uint reg, uint x, uint wide) {
  if (is_const(x)) {
    put_number(reg, const_low(x), wide != 0u ? const_high(x) : 0u);
  } else if (x != reg) {
    put_at(PLAIN, wide, 0x8bu, reg, x);
  }
}

/* The host register with an integer, which is SPARE if it was in none. */
uint use(uint x, uint spare, uint wide) {
  if (is_register(x)) {
    return x;
  }
  get(spare, x, wide);
  return spare;
}

uint float_prefix(uint type) { return type == TYPE_F64 ? PF2 : PF3; }

void get_float(uint reg, uint x, uint type) {
  if (x != reg) {
    bool copy = is_register(x);
    put_at(copy ? PLAIN : float_prefix(type), 0u, copy ? 0x128u : 0x110u, reg, x);
  }
}

uint use_float(uint x, uint spare, uint type) {
  if (is_register(x)) {
    return x;
  }
  get_float(spare, x, type);
  return spare;
}

/* The result is in the register where it lands. Writes it to the frame if it belongs
 * there. */
void finish() {
  uint type = RESULT_OF(item_at), r = ITEM(ITEM_TO);
  if (is_kept(item_at) && home_of(r, type) == NO_REGISTER) {
    bool floats = is_float(type);
    put_at(floats ? float_prefix(type) : PLAIN, floats ? 0u : wide_of(type),
           floats ? 0x111u : 0x89u, RAX, AT_FRAME | r);
  }
}

/* The result is in REG. */
void finish_from(uint reg) {
  uint type = RESULT_OF(item_at), to = landing(item_at);
  if (is_float(type)) {
    get_float(to, reg, type);
  } else {
    put_copy(wide_of(type), to, reg);
  }
  finish();
}

/* ---------- calls of C functions ---------- */

/* Keeps the caller-saved registers of this function in its frame around a call. */
void keep_registers(uint store) {
  put_keep(store, FACT(item_of, FACT_VOLATILE) | (FACT(item_of, FACT_FLOATS) << 16),
           FACT(item_of, FACT_KEPT));
}

/* Where an integer or bool is while the arguments of a C function are filled in. */
uint kept_at(uint x) {
  uint kept = FACT(item_of, FACT_VOLATILE);
  if (!is_register(x) || ((kept >> x) & 1u) == 0u) {
    return x;
  }
  return AT_KEPT |
         (FACT(item_of, FACT_KEPT) + 8u * COUNT_BITS(kept & ((1u << x) - 1u)));
}

void call_runtime(uint which) { put_call(CODE_STUBS + STUB_BYTES * which); }

/* The last two words in a numeric frame match TypedSite in compiled.c. Each
 * activation keeps its incoming chain and fills the caller fields before a
 * direct call. Only the runtime error path materializes full ZX frames. */
uint trace_site() { return FACT(item_of, FACT_FRAME) - 16u; }

/* Reports error CODE at the line of this item and does not return. */
void put_trap(uint code_number) {
  put_stack(PLAIN, 1u, 0x8bu, RSI, trace_site());
  put_number(RDX, code_number, 0u);
  put_number(RCX, ITEM(ITEM_LINE), 0u);
  put_number(R8, FUNCTION_FIELD(item_of, FUNCTION_ID), 0u);
  put_copy(1u, RDI, RBX);
  call_runtime(CALL_TYPED_TRAP);
}

/* Goes to a trap behind the code on condition CC. */
void trap_when(uint cc, uint code_number, uint label) {
  put_goto(FORM_LABEL, cc, label);
  side = 1u;
  put_label(label);
  put_trap(code_number);
  side = 0u;
}

/* Goes to code that rarely runs, behind the rest, at LABEL. It comes back to BACK. */
void put_aside(uint cc, uint label, uint back) {
  put_goto(FORM_LABEL, cc, label);
  put_label(back);
  side = 1u;
  put_label(label);
}

void put_back(uint back) {
  put_goto(FORM_LABEL, CC_ALWAYS, back);
  side = 0u;
}

/* ---------- comparisons ---------- */

/* The flags of a comparison for each predicate. Floats compare less and less-or-equal in
 * reverse, because only greater and greater-or-equal are false without an order. */
uint condition_of(uint j) {
  switch (DETAIL_OF(j)) {
  case 0u:
    return CC_E;
  case 1u:
    return CC_NE;
  case 2u:
    return CC_L;
  case 3u:
    return CC_LE;
  case 4u:
    return CC_G;
  case 5u:
    return CC_GE;
  case 6u:
    return CC_B;
  case 7u:
    return CC_BE;
  case 8u:
  case 10u:
  case 12u:
    return CC_A;
  default:
    return CC_AE;
  }
}

void compare_integers(uint x, uint y, uint wide) {
  if (is_const(x)) {
    get(RCX, x, wide);
    x = RCX;
  }
  if (is_short(y, wide)) {
    if (const_low(y) == 0u && is_register(x)) {
      put_rr(PLAIN, wide, 0x85u, x, x);
      return;
    }
    bool small = const_low(y) + 128u < 256u;
    put_at(PLAIN, wide, small ? 0x83u : 0x81u, 7u, x);
    with_number(small ? 1u : 4u, const_low(y));
    return;
  }
  if (is_const(y)) {
    get(RDX, y, wide);
    y = RDX;
  }
  bool reverse = !is_register(x) && is_register(y);
  uint left = reverse ? y : use(x, RCX, wide);
  put_at(PLAIN, wide, reverse ? 0x39u : 0x3bu, left, reverse ? x : y);
}

void item_compare() {
  uint type = TYPE_OF(item_at), predicate = DETAIL_OF(item_at);
  bool floats = is_float(type);
  if (floats) {
    bool reverse = predicate == 10u || predicate == 11u;
    uint left = use_float(at[reverse ? 1u : 0u], 1u, type);
    put_at(type == TYPE_F64 ? P66 : PLAIN, 0u, 0x12eu, left, at[reverse ? 0u : 1u]);
  } else {
    compare_integers(at[0], at[1], wide_of(type));
  }
  if ((needs[item_at] & NEED_VALUE) == 0u && !is_kept(item_at)) {
    return;
  }
  put_rr(PLAIN, 0u, 0x190u | condition_of(item_at), 0u, RAX);
  if (in_two_flags(item_at)) {
    /* Equal also needs an order, and unequal is true without one. */
    put_rr(PLAIN, 0u, 0x190u | (predicate == 0u ? CC_NP : CC_P), 0u, RCX);
    put_rr(PLAIN, 0u, predicate == 0u ? 0x23u : 0x0bu, RAX, RCX);
  }
  put_rr(PLAIN, 0u, 0x1b6u, landing(item_at), RAX);
  finish();
}

/* ---------- integers ---------- */

void divide(uint op, uint wide) {
  uint x = at[0], y = at[1], to = landing(item_at);
  bool is_signed = op == OP_SDIV || op == OP_SREM;
  bool rest = op == OP_SREM || op == OP_UREM;
  uint low = is_const(y) ? const_low(y) : 0u;
  uint high = is_const(y) && wide != 0u ? const_high(y) : 0u;
  bool known = low != 0u || high != 0u;
  if (known && !is_signed && high == 0u && (low & (low - 1u)) == 0u &&
      low < 0x80000000u) {
    /* A power of two. */
    get(to, x, wide);
    if (rest) {
      put_with(wide, 4u, to, low - 1u);
    } else if (low > 1u) {
      put_rr(PLAIN, wide, 0xc1u, 5u, to);
      with_number(1u, COUNT_BITS(low - 1u));
    }
    finish();
    return;
  }
  get(RCX, y, wide);
  get(RAX, x, wide);
  if (!known) {
    put_rr(PLAIN, wide, 0x85u, RCX, RCX);
    trap_when(CC_E, wide != 0u ? 2u : 1u, 0u);
  }
  if (is_signed) {
    if (!known || (low == 0xffffffffu && (wide == 0u || high == 0xffffffffu))) {
      /* The least number divided by -1 does not fit, and the processor faults. */
      put_rr(PLAIN, wide, 0x83u, 7u, RCX);
      with_number(1u, 0xffffffffu);
      put_goto(FORM_LABEL, CC_E, 1u);
      side = 1u;
      put_label(1u);
      put_rr(PLAIN, rest ? 0u : wide, rest ? 0x33u : 0xf7u, rest ? RDX : 3u,
             rest ? RDX : RAX);
      put_back(2u);
    }
    put_alone(wide, 0x99u, 0u);
  } else {
    put_rr(PLAIN, 0u, 0x33u, RDX, RDX);
  }
  put_rr(PLAIN, wide, 0xf7u, is_signed ? 7u : 6u, RCX);
  put_label(2u);
  finish_from(rest ? RDX : RAX);
}

void shift(uint op, uint wide, uint to) {
  uint field = op == OP_SHL ? 4u : op == OP_LSHR ? 5u : 7u;
  if (is_const(at[1])) {
    uint count = const_low(at[1]) & (wide != 0u ? 63u : 31u);
    get(to, at[0], wide);
    if (count != 0u) {
      put_rr(PLAIN, wide, 0xc1u, field, to);
      with_number(1u, count);
    }
  } else {
    get(RCX, at[1], 0u);
    get(to, at[0], wide);
    put_rr(PLAIN, wide, 0xd3u, field, to);
  }
  finish();
}

void item_integer() {
  uint op = DETAIL_OF(item_at), wide = wide_of(TYPE_OF(item_at));
  if (op >= OP_SDIV && op <= OP_UREM) {
    divide(op, wide);
    return;
  }
  uint x = at[0], y = at[1], to = landing(item_at);
  if (op == OP_SHL || op == OP_LSHR || op == OP_ASHR) {
    shift(op, wide, to);
    return;
  }
  if (op == OP_NEG) {
    get(to, x, wide);
    put_rr(PLAIN, wide, 0xf7u, 3u, to);
    finish();
    return;
  }
  if (op != OP_SUB && (is_const(x) || y == to)) {
    uint other = x;
    x = y;
    y = other;
  }
  if ((is_const(y) && !is_short(y, wide)) || (y == to && x != to)) {
    get(RCX, y, wide);
    y = RCX;
  }
  bool number = is_const(y);
  uint value = number ? const_low(y) : 0u;
  bool small = value + 128u < 256u;
  uint field = op == OP_ADD ? 0u : op == OP_BOR ? 1u : op == OP_BAND ? 4u
               : op == OP_SUB ? 5u : 6u;
  if (op == OP_MUL && number) {
    if (is_const(x)) {
      get(RDX, x, wide);
      x = RDX;
    }
    put_at(PLAIN, wide, small ? 0x6bu : 0x69u, to, x);
    with_number(small ? 1u : 4u, value);
  } else if (is_register(x) && x != to && (number || is_register(y)) &&
             (op == OP_ADD || (op == OP_SUB && number && value != 0x80000000u))) {
    /* A sum into a third register. */
    put_rm(PLAIN, wide, 0x8du, to, x, number ? NO_INDEX : y,
           op == OP_SUB ? 0u - value : value);
  } else {
    get(to, x, wide);
    if (number) {
      put_with(wide, field, to, value);
    } else {
      put_at(PLAIN, wide, op == OP_MUL ? 0x1afu : (field << 3) | 3u, to, y);
    }
  }
  finish();
}

/* ---------- floats ---------- */

void item_float() {
  uint type = TYPE_OF(item_at), op = DETAIL_OF(item_at);
  bool single = type == TYPE_F32;
  uint x = at[0], y = at[1], to = landing(item_at);
  if (op == OP_NEG) {
    get_float(to, x, type);
    put_place(PLAIN, 0x157u, to, single ? CODE_SIGN32 : CODE_SIGN64);
    finish();
    return;
  }
  if (op == OP_SQRT) {
    put_at(float_prefix(type), 0u, 0x151u, to, x);
    finish();
    return;
  }
  if (op == OP_FREM || op == OP_FLOOR || op == OP_CEIL || op == OP_TRUNC) {
    keep_registers(1u);
    if (op == OP_FREM) {
      get_float(1u, y, type);
    }
    get_float(0u, x, type);
    call_runtime(op == OP_FREM ? (single ? CALL_FMODF : CALL_FMOD)
                               : (single ? CALL_FLOORF : CALL_FLOOR) + (op - OP_FLOOR));
    keep_registers(0u);
    finish_from(0u);
    return;
  }
  if (y == to && x != to) {
    if (op == OP_ADD || op == OP_MUL) {
      y = x;
      x = to;
    } else {
      get_float(1u, y, type);
      y = 1u;
    }
  }
  get_float(to, x, type);
  put_at(float_prefix(type), 0u,
         op == OP_ADD   ? 0x158u
         : op == OP_MUL ? 0x159u
         : op == OP_SUB ? 0x15cu
                        : 0x15eu,
         to, y);
  finish();
}

/* ---------- conversions ---------- */

/* The integer at X as a float. */
void convert_integer(uint x, uint from, uint to_type, bool is_signed) {
  uint prefix = float_prefix(to_type);
  if (from == TYPE_I64 && !is_signed) {
    get(RAX, x, 1u);
    put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
    put_rr(PLAIN, 1u, 0x85u, RAX, RAX);
    put_goto(FORM_LABEL, CC_S, 0u);
    put_rr(prefix, 1u, 0x12au, 1u, RAX);
    put_label(1u);
    side = 1u;
    put_label(0u);
    /* Halve it, keep the bit that rounding needs, and double the result. */
    put_copy(1u, RCX, RAX);
    put_rr(PLAIN, 1u, 0xd1u, 5u, RAX);
    put_with(0u, 4u, RCX, 1u);
    put_rr(PLAIN, 1u, 0x0bu, RAX, RCX);
    put_rr(prefix, 1u, 0x12au, 1u, RAX);
    put_rr(prefix, 0u, 0x158u, 1u, 1u);
    put_back(1u);
  } else {
    /* An unsigned word is a positive number of 64 bits. */
    uint source = use(x, RCX, from == TYPE_I64 ? 1u : 0u);
    put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
    put_rr(prefix, from == TYPE_I64 || !is_signed ? 1u : 0u, 0x12au, 1u, source);
  }
  finish_from(1u);
}

/* Compare the truncated i64 in rax with its extended low word. The hardware
 * sentinel for NaN and overflow also fails both range checks. */
void check_low_word(bool is_signed) {
  put_rr(PLAIN, is_signed ? 1u : 0u, is_signed ? 0x63u : 0x8bu, RCX, RAX);
  put_rr(PLAIN, 1u, 0x3bu, RCX, RAX);
}

/* The double in xmm register X as a whole number, or a trap when it does not fit. */
void convert_checked(uint x, uint to_type, bool is_signed) {
  uint trap_code = ITEM(ITEM_Z);
  put_rr(PF2, 1u, 0x12cu, RAX, x);
  if (to_type == TYPE_I32) {
    check_low_word(is_signed);
    trap_when(CC_NE, trap_code, 0u);
    put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
    return;
  }
  if (is_signed) {
    /* Only the least number and whatever does not fit give this result. */
    put_with(1u, 7u, RAX, 1u);
    put_aside(CC_O, 0u, 1u);
    put_place(P66, 0x12eu, x, CODE_LOW63);
    put_goto(FORM_LABEL, CC_P, 2u);
    put_goto(FORM_LABEL, CC_E, 1u);
  } else {
    put_rr(PLAIN, 1u, 0x85u, RAX, RAX);
    put_aside(CC_S, 0u, 1u);
    get_float(1u, x, TYPE_F64);
    put_place(PF2, 0x15cu, 1u, CODE_TWO63);
    put_rr(PF2, 1u, 0x12cu, RAX, 1u);
    put_rr(PLAIN, 1u, 0x85u, RAX, RAX);
    put_goto(FORM_LABEL, CC_S, 2u);
    put_rr(PLAIN, 1u, 0x1bau, 7u, RAX);
    with_number(1u, 63u);
    put_goto(FORM_LABEL, CC_ALWAYS, 1u);
  }
  put_label(2u);
  put_trap(trap_code);
  side = 0u;
}

void convert_float(uint x, uint from, uint to_type, uint convert_mode) {
  uint source = use_float(x, 1u, from);
  if (from == TYPE_F32) {
    put_rr(PF3, 0u, 0x15au, 1u, source);
    source = 1u;
  }
  if (convert_mode != 10u) {
    convert_checked(source, to_type, convert_mode == 5u);
  } else {
    /* The lower half, also of a number that 64 bits cannot hold. */
    put_rr(PF2, 1u, 0x12cu, RAX, source);
    put_with(1u, 7u, RAX, 1u);
    put_aside(CC_O, 0u, 1u);
    keep_registers(1u);
    get_float(0u, source, TYPE_F64);
    put_place(PF2, 0x110u, 1u, CODE_TWO32);
    call_runtime(CALL_FMOD);
    put_rr(PF2, 1u, 0x12cu, RAX, 0u);
    keep_registers(0u);
    put_back(1u);
    put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
  }
  finish_from(RAX);
}

void item_convert() {
  uint from = TYPE_OF(item_at), convert_mode = DETAIL_OF(item_at);
  uint to_type = RESULT_OF(item_at), x = at[0];
  if (convert_mode == 3u || convert_mode == 4u) {
    convert_integer(x, from, to_type, convert_mode == 3u);
    return;
  }
  if (convert_mode == 5u || convert_mode == 6u || convert_mode == 10u) {
    convert_float(x, from, to_type, convert_mode);
    return;
  }
  uint to = landing(item_at);
  if (convert_mode == 7u || convert_mode == 8u) {
    put_at(convert_mode == 7u ? PF3 : PF2, 0u, 0x15au, to, x);
  } else if (convert_mode == 1u) {
    put_at(PLAIN, 1u, 0x63u, to, is_const(x) ? use(x, RCX, 0u) : x);
  } else if (convert_mode != 9u) {
    /* The low half. The upper one becomes clear. */
    if (is_register(x)) {
      put_rr(PLAIN, 0u, 0x8bu, to, x);
    } else {
      get(to, x, 0u);
    }
  } else if (is_float(from) && is_register(x)) {
    put_rr(P66, wide_of(from), 0x17eu, x, to); /* the same bits as another type */
  } else if (is_float(from)) {
    get(to, x, wide_of(from));
  } else {
    put_rr(P66, wide_of(from), 0x16eu, to, use(x, RCX, wide_of(from)));
  }
  finish();
}

/* ---------- linear memory ---------- */

void item_load() {
  uint kind = DETAIL_OF(item_at), address = use(at[0], RCX, 0u);
  bool floats = kind == 6u || kind == 7u;
  uint op = floats         ? 0x110u
            : kind == 0u   ? 0x1b6u
            : kind == 1u   ? 0x1beu
            : kind == 2u   ? 0x1b7u
            : kind == 3u   ? 0x1bfu
                           : 0x8bu;
  put_rm(kind == 6u   ? PF3
         : kind == 7u ? PF2
                      : PLAIN,
         kind == 5u ? 1u : 0u, op, landing(item_at), R14, address, 0u);
  finish();
}

void item_store() {
  uint kind = DETAIL_OF(item_at), type = TYPE_OF(item_at);
  uint address = use(at[0], RCX, 0u), value = at[1];
  uint wide = kind == 3u || kind == 6u ? 1u : 0u;
  if (is_float(type)) {
    uint from = use_float(value, 1u, type);
    put_rm(float_prefix(type), 0u, 0x111u, from, R14, address, 0u);
  } else if (is_const(value) && (kind == 6u ? const_low(value) < 0x80000000u
                                            : is_short(value, wide_of(type)))) {
    uint bytes = kind == 0u ? 1u : kind == 1u ? 2u : 4u;
    put_rm(kind == 1u ? P66 : PLAIN, wide, kind == 0u ? 0xc6u : 0xc7u, 0u, R14, address,
           0u);
    with_number(bytes, const_low(value));
  } else {
    uint from = use(value, RDX, wide_of(type));
    put_rm(kind == 1u ? P66 : PLAIN, wide, kind == 0u ? 0x88u : 0x89u, from, R14, address,
           0u);
  }
}

/* Any memory operation, by the runtime. Its result is in rax. */
void call_memory() {
  uint count = COUNT_BITS((ITEM(ITEM_KIND) >> ITEM_OPERANDS_SHIFT) & 7u);
  keep_registers(1u);
  put_number(RSI, DETAIL_OF(item_at), 0u);
  for (uint k = 0u; k < count; k++) {
    get(k == 0u ? RDX : k == 1u ? RCX : R8, kept_at(at[k]), 0u);
  }
  put_copy(1u, RDI, RBX);
  call_runtime(CALL_MEMORY);
  keep_registers(0u);
}

/* Stores zeros at r14 + rax + DONE. */
void clear_bytes(uint bytes, uint done) {
  if (bytes == 16u) {
    put_rm(PLAIN, 0u, 0x111u, 1u, R14, RAX, done);
  } else if (bytes == 8u) {
    put_rm(P66, 0u, 0x1d6u, 1u, R14, RAX, done);
  } else {
    put_rm(PLAIN, 0u, bytes == 4u ? 0xc7u : 0xc6u, 0u, R14, RAX, done);
    with_number(bytes, 0u);
  }
}

/* Clears BYTES at r14 + rax. */
void clear_frame(uint bytes) {
  uint whole = bytes & ~15u, done = 0u;
  put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
  if (bytes > 128u) {
    put_rm(PLAIN, 1u, 0x8du, RDX, R14, RAX, whole);
    put_number(RCX, 0u - whole, 0xffffffffu);
    put_label(3u);
    put_rm(PLAIN, 0u, 0x111u, 1u, RDX, RCX, 0u);
    put_with(1u, 0u, RCX, 16u);
    put_goto(FORM_SKIP, CC_NE, 3u);
    done = whole;
  }
  if (bytes > 16u && whole != bytes) {
    clear_bytes(16u, bytes - 16u);
    bytes = whole;
  }
  while (done < bytes) {
    uint left = bytes - done;
    uint size = left >= 16u ? 16u : left >= 8u ? 8u : left >= 4u ? 4u : 1u;
    clear_bytes(size, done);
    done += size;
  }
}

void item_memory() {
  uint op = DETAIL_OF(item_at), x = at[0];
  if (op == MEMORY_LEAVE) {
    if (is_const(x)) {
      put_rm(PLAIN, 0u, 0x81u, 0u, RBX, NO_INDEX, 8u);
      with_number(4u, (const_low(x) + 15u) & ~15u);
    } else {
      get(RCX, x, 0u);
      put_with(0u, 0u, RCX, 15u);
      put_with(0u, 4u, RCX, 0xfffffff0u);
      put_rm(PLAIN, 0u, 0x01u, RCX, RBX, NO_INDEX, 8u);
    }
    return;
  }
  bool inline_frame = op == MEMORY_ENTER && is_const(x) && const_low(x) <= 0x00100000u;
  if (inline_frame) {
    /* A frame that fits. The runtime makes a missing stack and reports a full one. */
    uint frame = (const_low(x) + 15u) & ~15u;
    put_rm(PLAIN, 0u, 0x8bu, RAX, RBX, NO_INDEX, 8u);
    put_copy(0u, RCX, RAX);
    put_rm(PLAIN, 0u, 0x2bu, RCX, RBX, NO_INDEX, 12u);
    put_with(0u, 7u, RCX, frame);
    put_goto(FORM_LABEL, CC_BE, 0u);
    put_with(0u, 5u, RAX, frame);
    put_rm(PLAIN, 0u, 0x89u, RAX, RBX, NO_INDEX, 8u);
    clear_frame(const_low(x));
    put_label(1u);
    side = 1u;
    put_label(0u);
  }
  call_memory();
  if (RESULT_OF(item_at) != TYPE_VOID) {
    put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
  }
  if (inline_frame) {
    put_back(1u);
  }
  if (RESULT_OF(item_at) != TYPE_VOID) {
    finish_from(RAX);
  }
}

/* Leaves the address of the slots of module Y in rcx. */
void put_globals() {
  put_rm(PLAIN, 1u, 0x8bu, RCX, RBX, NO_INDEX, 32u);
  put_rm(PLAIN, 1u, 0x8bu, RCX, RCX, NO_INDEX, 8u * ITEM(ITEM_Y));
}

/* A module keeps an i64 as it is and other numbers as doubles. */
void item_global_get() {
  uint type = RESULT_OF(item_at), offset = 16u * ITEM(ITEM_Z) + 8u;
  put_globals();
  put_rm(type == TYPE_I64 ? PLAIN : PF2, is_float(type) ? 0u : 1u,
         type == TYPE_I32   ? 0x12cu
         : type == TYPE_I64 ? 0x8bu
         : type == TYPE_F32 ? 0x15au
                            : 0x110u,
         landing(item_at), RCX, NO_INDEX, offset);
  finish();
}

void item_global_set() {
  uint type = TYPE_OF(item_at), offset = 16u * ITEM(ITEM_Z) + 8u, from = 1u;
  if (is_float(type)) {
    from = use_float(at[0], 1u, type);
    if (type == TYPE_F32) {
      put_rr(PF3, 0u, 0x15au, 1u, from);
      from = 1u;
    }
  } else {
    from = use(at[0], RDX, wide_of(type));
    if (type == TYPE_I32) {
      put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
      put_rr(PF2, 1u, 0x12au, 1u, from);
      from = 1u;
    }
  }
  put_globals();
  bool word = type == TYPE_I64;
  put_rm(word ? PLAIN : PF2, word ? 1u : 0u, word ? 0x89u : 0x111u, from, RCX, NO_INDEX,
         offset);
}

/* ---------- calls and control flow ---------- */

/* Writes an argument into the frame. DATA asks for all 64 bits of a smaller one. */
void item_pass() {
  uint type = TYPE_OF(item_at), x = at[0], offset = 8u * ITEM(ITEM_Y);
  uint wide = ITEM(ITEM_DATA) != 0u ? 1u : wide_of(type);
  if (is_const(x) && is_short(x, wide_of(type)) &&
      (wide == wide_of(type) || const_low(x) < 0x80000000u)) {
    put_stack(PLAIN, wide, 0xc7u, 0u, offset);
    with_number(4u, const_low(x));
  } else if (is_float(type) && is_register(x) && wide == wide_of(type)) {
    put_stack(float_prefix(type), 0u, 0x111u, x, offset);
  } else {
    if (is_float(type) && is_register(x)) {
      put_rr(P66, 0u, 0x17eu, x, RCX);
      x = RCX;
    }
    put_stack(PLAIN, wide, 0x89u, use(x, RCX, wide_of(type)), offset);
  }
}

void item_call() {
  keep_registers(1u);
  if (ITEM(ITEM_LINE) != 0u) {
    put_stack(PLAIN, 0u, 0xc7u, 0u, trace_site() + 8u);
    with_number(4u, FUNCTION_FIELD(item_of, FUNCTION_ID));
    put_stack(PLAIN, 0u, 0xc7u, 0u, trace_site() + 12u);
    with_number(4u, ITEM(ITEM_LINE));
    put_stack(PLAIN, 1u, 0x8du, RSI, trace_site());
  } else {
    put_stack(PLAIN, 1u, 0x8bu, RSI, trace_site());
  }
  put_call(code_base + sizes[ITEM(ITEM_Z)]);
  keep_registers(0u);
  if (RESULT_OF(item_at) != TYPE_VOID) {
    finish_from(RAX);
  }
}

/* Calls a function without machine code. The runtime makes its frame. Arguments and
 * result are 64-bit words. The frame has the first two arguments after the others. */
void item_bridge() {
  uint count = ITEM(ITEM_Y), type = RESULT_OF(item_at);
  uint rest = count > 2u ? count - 2u : 0u;
  keep_registers(1u);
  if (count > 0u) {
    put_stack(PLAIN, 1u, 0x8bu, R8, 8u * rest);
  }
  if (count > 1u) {
    put_stack(PLAIN, 1u, 0x8bu, R9, 8u * rest + 8u);
  }
  put_number(RSI, ITEM(ITEM_Z), 0u);
  put_number(RDX, FUNCTION_FIELD(item_of, FUNCTION_ID), 0u);
  put_number(RCX, ITEM(ITEM_LINE), 0u);
  put_copy(1u, RDI, RBX);
  put_rr(PLAIN, 0u, 0x33u, RAX, RAX);
  call_runtime(CALL_TYPED_CALL);
  keep_registers(0u);
  if (type == TYPE_VOID) {
    return;
  }
  if (is_float(type)) {
    put_rr(P66, wide_of(type), 0x16eu, 0u, RAX);
  } else if (type == TYPE_I32) {
    put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
  } else if (type == TYPE_BOOL) {
    put_with(0u, 4u, RAX, 1u);
  }
  finish_from(RAX);
}

/* Counts a call as one for each KiB that its frame may take. */
void count_calls(uint op) {
  if (FUNCTION_FIELD(item_of, FUNCTION_CALLS) != 0u) {
    put_with(0u, op, R15, (FACT(item_of, FACT_FRAME) + 8u + 1023u) >> 10);
  }
}

void item_head() {
  put_with(1u, 5u, RSP, FACT(item_of, FACT_FRAME));
  put_stack(PLAIN, 1u, 0x89u, RSI, trace_site());
  count_calls(5u);
  if (FUNCTION_FIELD(item_of, FUNCTION_CALLS) != 0u) {
    trap_when(CC_S, 0u, 0u);
  }
  put_keep(1u, FACT(item_of, FACT_SAVED), FACT(item_of, FACT_OWN));
}

void item_return() {
  uint type = TYPE_OF(item_at);
  if (has_operand(0u)) {
    if (is_float(type)) {
      get_float(0u, at[0], type);
    } else {
      get(RAX, at[0], wide_of(type));
    }
  }
  put_keep(0u, FACT(item_of, FACT_SAVED), FACT(item_of, FACT_OWN));
  count_calls(0u);
  put_with(1u, 0u, RSP, FACT(item_of, FACT_FRAME));
  put_alone(0u, 0xc3u, 0u);
}

/* The room for arguments that keeps the stack a multiple of sixteen at a call. */
uint entry_room() { return 8u * (FUNCTION_FIELD(item_of, FUNCTION_ARITY) | 1u); }

/* The entry that the runtime calls: u32 f(context, registers, arguments, locals, count).
 * It saves the registers that belong to a C caller. */
void item_entry() {
  put_alone(0u, 0x50u, RBX);
  put_alone(0u, 0x50u, RBP);
  for (uint reg = R12; reg <= R15; reg++) {
    put_alone(0u, 0x50u, reg);
  }
  put_with(1u, 5u, RSP, entry_room());
  put_copy(1u, R12, RDI);
  put_copy(1u, RBP, RSI);
  put_copy(1u, R13, RDX);
  call_runtime(CALL_TYPED_CALLS);
  put_copy(0u, R15, RAX);
  put_copy(1u, RDI, R12);
  call_runtime(CALL_TYPED_MEMORY);
  put_copy(1u, RBX, RAX);
  put_rm(PLAIN, 1u, 0x8bu, R14, RBX, NO_INDEX, 0u);
}

void item_take() {
  uint type = TYPE_OF(item_at), k = ITEM(ITEM_X);
  if (is_float(type)) {
    put_rm(PF2, 0u, type == TYPE_F32 ? 0x15au : 0x110u, 0u, R13, NO_INDEX, 16u * k + 8u);
    put_stack(PF2, 0u, 0x111u, 0u, 8u * k);
    return;
  }
  if (type == TYPE_BOOL) {
    /* A number other than zero is true, and so is NaN. */
    put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
    put_rm(P66, 0u, 0x12eu, 1u, R13, NO_INDEX, 16u * k + 8u);
    put_rr(PLAIN, 0u, 0x190u | CC_P, 0u, RCX);
    put_rr(PLAIN, 0u, 0x190u | CC_NE, 0u, RAX);
    put_rr(PLAIN, 0u, 0x0bu, RAX, RCX);
    put_rr(PLAIN, 0u, 0x1b6u, RAX, RAX);
  } else {
    put_copy(1u, RDI, R13);
    put_number(RSI, k, 0u);
    call_runtime(type == TYPE_I32 ? CALL_TYPED_I32 : CALL_TYPED_I64);
  }
  put_stack(PLAIN, 1u, 0x89u, RAX, 8u * k);
}

/* The result goes to the first register, and its number is the value returned. */
void item_entered() {
  uint type = TYPE_OF(item_at);
  put_number(RSI, 0u, 0u); /* No direct caller at the runtime boundary. */
  put_call(code_base + sizes[item_at + 1u]);
  if (type == TYPE_BOOL || type == TYPE_I32 || type == TYPE_VOID) {
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  }
  if (type == TYPE_BOOL || type == TYPE_I32) {
    put_rr(PF2, 1u, 0x12au, 0u, RAX);
  } else if (type == TYPE_I64) {
    put_rr(P66, 1u, 0x16eu, 0u, RAX);
  } else if (type == TYPE_F32) {
    put_rr(PF3, 0u, 0x15au, 0u, 0u);
  }
  put_rm(PLAIN, 0u, 0xc7u, 0u, RBP, NO_INDEX, 0u);
  with_number(4u, type == TYPE_VOID   ? TAG_VOID
                  : type == TYPE_I64  ? TAG_WORD
                  : type == TYPE_BOOL ? TAG_BOOLEAN
                                      : TAG_NUMBER);
  put_rm(PF2, 0u, 0x111u, 0u, RBP, NO_INDEX, 8u);
  put_rr(PLAIN, 0u, 0x33u, RAX, RAX);
  put_with(1u, 0u, RSP, entry_room());
  for (uint reg = R15; reg >= R12; reg--) {
    put_alone(0u, 0x58u, reg);
  }
  put_alone(0u, 0x58u, RBP);
  put_alone(0u, 0x58u, RBX);
  put_alone(0u, 0xc3u, 0u);
}

void item_argument() {
  uint type = RESULT_OF(item_at);
  uint offset = FACT(item_of, FACT_FRAME) + 8u + 8u * ITEM(ITEM_X);
  bool floats = is_float(type);
  put_stack(floats ? float_prefix(type) : PLAIN, floats ? 0u : wide_of(type),
            floats ? 0x110u : 0x8bu, landing(item_at), offset);
  finish();
}

/* A constant is written only for the operations that cannot tell which one they get.
 * It leaves rax, xmm0 and the flags alone. */
void item_const() {
  uint type = RESULT_OF(item_at), r = ITEM(ITEM_TO), x = AT_CONST | item_at;
  if (!is_kept(item_at)) {
    return;
  }
  uint home = home_of(r, type);
  if (home != NO_REGISTER && is_float(type)) {
    get_float(home, x, type);
  } else if (home != NO_REGISTER) {
    get(home, x, wide_of(type));
  } else if (is_short(x, wide_of(type))) {
    put_at(PLAIN, wide_of(type), 0xc7u, 0u, AT_FRAME | r);
    with_number(4u, const_low(x));
  } else {
    get(RCX, x, 1u);
    put_at(PLAIN, 1u, 0x89u, RCX, AT_FRAME | r);
  }
}

void item_move() {
  uint type = RESULT_OF(item_at), to = landing(item_at);
  if (is_float(type)) {
    get_float(to, at[0], type);
  } else {
    get(to, at[0], wide_of(type));
  }
  finish();
}

void item_not() {
  uint to = landing(item_at);
  get(to, at[0], 0u);
  put_with(0u, 6u, to, 1u);
  finish();
}

void item_select() {
  uint type = RESULT_OF(item_at), wide = wide_of(type);
  uint c = at[0], cc = flags == NO_ITEM ? CC_NE : condition_of(flags);
  if (is_float(type)) {
    get_float(1u, at[2], type);
    get_float(2u, at[1], type);
    if (flags == NO_ITEM) {
      c = use(c, RCX, 0u);
      put_rr(PLAIN, 0u, 0x85u, c, c);
    }
    put_goto(FORM_SKIP, cc, 0u);
    put_rr(PLAIN, 0u, 0x128u, 2u, 1u);
    put_label(0u);
    finish_from(2u);
    return;
  }
  get(RDX, at[1], wide);
  if (flags == NO_ITEM) {
    get(RCX, c, 0u);
  }
  get(RAX, at[2], wide);
  if (flags == NO_ITEM) {
    put_rr(PLAIN, 0u, 0x85u, RCX, RCX);
  }
  put_rr(PLAIN, wide, 0x140u | cc, RAX, RDX);
  finish_from(RAX);
}

/* A jump to another item. x86_shrink finds out whether it can be short. */
void put_jump(uint cc) {
  uint near = needs[item_at] & (NEED_NEAR | NEED_NOTHING);
  if (near != NEED_NOTHING) {
    uint form = near == 0u ? FORM_GOTO : FORM_NEAR;
    put_listed(jump_opcode(cc, form), form, code_base + sizes[ITEM(ITEM_Z)], 0u);
    saving += cc == CC_ALWAYS ? 3u : 4u;
  }
}

void item_branch() {
  uint x = at[0];
  if (flags != NO_ITEM) {
    if (!in_two_flags(flags)) {
      put_jump(condition_of(flags) ^ 1u);
    } else if (DETAIL_OF(flags) == 0u) {
      put_jump(CC_NE);
      put_jump(CC_P);
    } else {
      /* Without an order they are unequal. */
      put_goto(FORM_SKIP, CC_P, 0u);
      put_jump(CC_E);
      put_label(0u);
    }
    return;
  }
  if (is_const(x)) {
    if (const_low(x) == 0u) {
      put_jump(CC_ALWAYS);
    }
    return;
  }
  if (is_register(x)) {
    put_rr(PLAIN, 0u, 0x85u, x, x);
  } else {
    put_at(PLAIN, 0u, 0x83u, 7u, x);
    with_number(1u, 0u);
  }
  put_jump(CC_E);
}

#include "x86_dynamic.glsl"

/* ---------- the shaders' work ---------- */

/* An operation that does nothing but give a result, which nobody reads. */
bool is_idle(uint i) {
  uint kind = KIND_OF(i);
  if (kind == KIND_INTEGER ? DETAIL_OF(i) >= OP_SDIV && DETAIL_OF(i) <= OP_UREM
                           : kind != KIND_ARGUMENT && kind != KIND_MOVE &&
                                 kind != KIND_FLOAT && kind != KIND_COMPARE &&
                                 kind != KIND_SELECT && kind != KIND_NOT &&
                                 kind != KIND_GLOBAL_GET) {
    return false;
  }
  return (needs[i] & (NEED_FRAME | NEED_VALUE | NEED_FLAGS)) == 0u && !is_kept(i);
}

void list_item(uint i) {
  switch (KIND_OF(i)) {
  case KIND_ENTRY:
    item_entry();
    break;
  case KIND_TAKE:
    item_take();
    break;
  case KIND_ENTERED:
    item_entered();
    break;
  case KIND_HEAD:
    item_head();
    break;
  case KIND_TAIL:
    /* A verified function ends before, with a jump or a return. */
    if (KIND_OF(i - 1u) != KIND_JUMP && KIND_OF(i - 1u) != KIND_RETURN &&
        KIND_OF(i - 1u) != KIND_GO && KIND_OF(i - 1u) != KIND_ANSWER) {
      call_runtime(CALL_MISSING_RETURN);
    }
    break;
  case KIND_CONST:
    item_const();
    break;
  case KIND_ARGUMENT:
    item_argument();
    break;
  case KIND_MOVE:
    item_move();
    break;
  case KIND_INTEGER:
    item_integer();
    break;
  case KIND_FLOAT:
    item_float();
    break;
  case KIND_COMPARE:
    item_compare();
    break;
  case KIND_CONVERT:
    item_convert();
    break;
  case KIND_SELECT:
    item_select();
    break;
  case KIND_NOT:
    item_not();
    break;
  case KIND_GLOBAL_GET:
    item_global_get();
    break;
  case KIND_GLOBAL_SET:
    item_global_set();
    break;
  case KIND_LOAD:
    item_load();
    break;
  case KIND_STORE:
    item_store();
    break;
  case KIND_MEMORY:
    item_memory();
    break;
  case KIND_PASS:
    item_pass();
    break;
  case KIND_CALL:
    item_call();
    break;
  case KIND_BRIDGE:
    item_bridge();
    break;
  case KIND_JUMP:
    put_jump(CC_ALWAYS);
    break;
  case KIND_BRANCH:
    item_branch();
    break;
  case KIND_RETURN:
    item_return();
    break;
  default:
    if (!list_dynamic(i)) {
      atomicMax(facts[item_of * FACT_WORDS + FACT_ERROR], i + 1u);
    }
    break;
  }
}

void x86_item(uint i) {
  bool write = mode == MODE_WRITE;
  start_item(i);
  side = 0u;
  saving = 0u;
  list_count = 0u;
  place[0] = write ? code_base + sizes[i] : 0u;
  place[1] = write ? code_base + sizes[item_count + i] : 0u;
  if (write && (KIND_OF(i) == KIND_ENTRY || KIND_OF(i) == KIND_START)) {
    facts[item_of * FACT_WORDS + FACT_ENTRY] = place[0];
  }
  if (!is_idle(i)) {
    if (!IS_DYNAMIC(i)) {
      find_operands();
    }
    list_item(i);
  }
  x86_encode(write);
  if (!write) {
    new_sizes[i] = place[0];
    new_sizes[item_count + i] = place[1];
    if (saving != 0u) {
      atomicOr(needs[i], saving << NEED_SAVED_SHIFT);
    }
  }
}

/* The sizes once more, with short jumps. Everything only comes closer by them. */
void x86_shrink(uint i) {
  uint bytes = sizes[i + 1u] - sizes[i], saved = needs[i] >> NEED_SAVED_SHIFT;
  if (saved != 0u) {
    uint target = items[i * ITEM_WORDS + ITEM_Z];
    uint apart = target > i ? sizes[target] - sizes[i + 1u] : sizes[i + 1u] - sizes[target];
    bool jump = KIND_OF(i) == KIND_JUMP || KIND_OF(i) == KIND_GO;
    if (jump && target > i && apart == 0u) {
      atomicOr(needs[i], NEED_NOTHING);
      bytes = 0u;
    } else if (apart <= 112u) {
      atomicOr(needs[i], NEED_NEAR);
      bytes -= saved;
    }
  }
  new_sizes[i] = bytes;
  new_sizes[item_count + i] = sizes[item_count + i + 1u] - sizes[item_count + i];
}

/* The jump targets, the loops and the writers of each register. */
void x86_mark(uint i) {
  start_item(i);
  uint kind = KIND_OF(i), r = ITEM(ITEM_TO);
  if (kind == KIND_JUMP || kind == KIND_BRANCH || kind == KIND_GO || kind == KIND_WHEN) {
    uint target = ITEM(ITEM_Z);
    atomicOr(labels[target], 1u);
    if (target <= i) {
      atomicAdd(depths[target], 1u);
      atomicAdd(depths[i + 1u], 0xffffffffu);
    }
  }
  if (r != NO_REGISTER && !IS_DYNAMIC(i)) {
    atomicAdd(writers[2u * (item_base + r)], 1u);
    /* Only a single writer matters, so it is no matter which of several stays. */
    atomicMax(writers[2u * (item_base + r) + 1u], i);
  }
}

/* ---------- registers ---------- */

#define PLACES 12u

uint best_register[PLACES], best_uses[PLACES], best_count;

/* The registers of function F that are read most, as integers or as floats. */
void find_best(uint f, uint floats, uint limit) {
  uint count = FUNCTION_FIELD(f, FUNCTION_REGISTERS);
  uint base = FUNCTION_FIELD(f, FUNCTION_BASE);
  best_count = 0u;
  for (uint r = 0u; r < count; r++) {
    uint n = uses[2u * (base + r) + floats];
    if (n == 0u || (best_count == limit && best_uses[limit - 1u] >= n)) {
      continue;
    }
    uint k = best_count < limit ? best_count : limit - 1u;
    while (k > 0u && best_uses[k - 1u] < n) {
      best_uses[k] = best_uses[k - 1u];
      best_register[k] = best_register[k - 1u];
      k--;
    }
    best_uses[k] = n;
    best_register[k] = r;
    if (best_count < limit) {
      best_count++;
    }
  }
}

/* Gives the values that function F reads most a host register, and lays out its frame.
 * A register that C functions preserve costs a store and a load, any other as much at
 * each call. */
void x86_home(uint f) {
  uint base = FUNCTION_FIELD(f, FUNCTION_BASE), cost = FACT(f, FACT_COST);
  uint saved = 0u, kept = 0u, floats = 0u, own = 0u, others = 0u;
  find_best(f, 0u, 9u);
  for (uint k = 0u; k < best_count; k++) {
    uint n = best_uses[k], reg = NO_REGISTER;
    bool own_pays = own < 3u && n > 2u, other_pays = others < 6u && n > 2u * cost;
    if (own_pays && (cost != 0u || !other_pays)) {
      reg = own == 0u ? RBP : R12 + (own - 1u);
      own++;
      saved |= 1u << reg;
    } else if (other_pays) {
      reg = RSI + others;
      others++;
      kept |= 1u << reg;
    }
    if (reg != NO_REGISTER) {
      homes[2u * (base + best_register[k])] = reg;
    }
  }
  find_best(f, 1u, 12u);
  for (uint k = 0u; k < best_count; k++) {
    if (best_uses[k] > 2u * cost) {
      homes[2u * (base + best_register[k]) + 1u] = 4u + k;
      floats |= 16u << k;
    }
  }
  uint words = FUNCTION_FIELD(f, FUNCTION_OUT) + FUNCTION_FIELD(f, FUNCTION_REGISTERS);
  FACT(f, FACT_SAVED) = saved;
  FACT(f, FACT_VOLATILE) = kept;
  FACT(f, FACT_FLOATS) = floats;
  FACT(f, FACT_KEPT) = 8u * words;
  words += COUNT_BITS(kept) + COUNT_BITS(floats);
  FACT(f, FACT_OWN) = 8u * words;
  words += own + 2u; /* TypedSite */
  /* A call leaves the stack eight bytes off a multiple of sixteen. */
  FACT(f, FACT_FRAME) = 8u * (words | 1u);
}
