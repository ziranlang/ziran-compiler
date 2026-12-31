/* Machine code for C on x86-64 Linux. Read as C99 and as GLSL, so that the GPU and the
 * processor write the same bytes.
 *
 * The planner in machine/ has chosen the operations and the place of every operand. For
 * each item, machine_item lists its instructions: first only to count the bytes, and at
 * last for good. Between the two, machine_shrink makes jumps short whose target is
 * near.
 *
 * rax, rcx, rdx and xmm0 to xmm2 are free within an item and never hold a value from
 * one item to the next, except around calls. rcx and rdx hold the parts of an address
 * that live in the frame. No item leaves flags for another. */

/* GLSL has no use for these two. C keeps the functions and the state to itself. */
#ifndef RULE
#define RULE
#define STATE
#endif
#include "machine_encode.glsl"

STATE uint item_at;    /* the item being written, */
STATE uint item_first; /* and its first word */
STATE uint item_type, item_result, item_detail;
STATE uint saving;

#define ITEM(field) items[item_first + field]

RULE bool is_float(uint type) {
  return type >= T_F32;
}

RULE uint wide_of(uint type) {
  return type == T_I64 ? 1u : 0u;
}

RULE bool is_register(uint x) {
  return x < 16u;
}

/* ---------- operands ---------- */

#define NO_BASE 16u

STATE uint base, index_at, scale, offset; /* where the memory of this item is */
STATE bool absolute;                      /* and OFFSET is the relocation of a symbol */

/* Brings an address into registers. */
RULE void find_address() {
  base = ITEM(MI_BASE);
  index_at = ITEM(MI_INDEX);
  scale = (ITEM(MI_KIND) >> MI_SCALE_SHIFT) & 3u;
  offset = ITEM(MI_OFFSET);
  absolute = (ITEM(MI_KIND) >> MI_FLAG_SHIFT & FLAG_ABSOLUTE) != 0u;
  if (base == AT_SYMBOL) {
    return;
  }
  if (base == AT_NONE) {
    base = NO_BASE;
  } else if (!is_register(base)) {
    put_stack(PLAIN, 1u, 0x8bu, RCX, base & ~AT_FRAME);
    base = RCX;
  }
  if (index_at == AT_NONE) {
    index_at = NO_INDEX;
  } else if (!is_register(index_at)) {
    put_stack(PLAIN, (ITEM(MI_KIND) >> MI_FLAG_SHIFT & FLAG_NARROW) != 0u ? 0u : 1u,
              0x8bu, RDX, index_at & ~AT_FRAME);
    index_at = RDX;
  }
}

/* An instruction whose second operand is the memory of this item. */
RULE void put_memory(uint prefix, uint wide, uint op, uint reg) {
  if (base == AT_SYMBOL) {
    put_listed(op | (prefix << 10) | (wide << 12) | (reg << 16), FORM_SYMBOL, index_at);
  } else if (absolute) {
    put_listed(op | (prefix << 10) | (wide << 12) | (reg << 16) | ((base & 15u) << 20) |
                   (index_at << 24),
               FORM_FIXED, offset);
    list[LIST_WORDS * list_count - 1u] = scale | (base == NO_BASE ? 4u : 0u);
  } else {
    put_rm(prefix, wide, op, reg, base, index_at, scale, offset);
  }
}

/* An instruction whose second operand is at X. */
RULE void put_at(uint prefix, uint wide, uint op, uint reg, uint x) {
  if (is_register(x)) {
    put_rr(prefix, wide, op, reg, x);
  } else if (x == AT_MEMORY) {
    put_memory(prefix, wide, op, reg);
  } else {
    put_stack(prefix, wide, op, reg, x & ~AT_FRAME);
  }
}

/* Loads an integer. */
RULE void get(uint reg, uint x, uint wide) {
  if (x == AT_NUMBER) {
    uint value = ITEM(MI_VALUE);
    put_number(reg, value, wide != 0u ? 0u - (value >> 31) : 0u);
  } else if (x != reg) {
    put_at(PLAIN, wide, 0x8bu, reg, x);
  }
}

/* The register with an integer, which is SPARE if it was in none. */
RULE uint use(uint x, uint spare, uint wide) {
  if (is_register(x)) {
    return x;
  }
  get(spare, x, wide);
  return spare;
}

RULE uint float_prefix(uint type) {
  return type == T_F64 ? PF2 : PF3;
}

RULE void get_float(uint reg, uint x, uint type) {
  if (x == reg) {
    return;
  }
  if (is_register(x)) {
    put_rr(PLAIN, 0u, 0x128u, reg, x);
  } else {
    put_at(type == T_V128 ? PLAIN : float_prefix(type), 0u, 0x110u, reg, x);
  }
}

RULE uint use_float(uint x, uint spare, uint type) {
  if (is_register(x)) {
    return x;
  }
  get_float(spare, x, type);
  return spare;
}

/* The register to work in for a result at TO. */
RULE uint work_for(uint to) {
  return is_register(to) ? to : RAX;
}

/* Puts an integer or float from REG where it belongs. */
RULE void set(uint to, uint reg, uint type) {
  if (is_float(type)) {
    if (is_register(to)) {
      get_float(to, reg, type);
    } else {
      put_stack(type == T_V128 ? PLAIN : float_prefix(type), 0u, 0x111u, reg,
                to & ~AT_FRAME);
    }
  } else if (is_register(to)) {
    put_copy(wide_of(type), to, reg);
  } else {
    put_stack(PLAIN, wide_of(type), 0x89u, reg, to & ~AT_FRAME);
  }
}

/* ---------- moves ---------- */

RULE void item_move() {
  uint to = ITEM(MI_TO), x = ITEM(MI_X), type = item_type;
  if (is_float(type)) {
    /* xmm0 may hold an argument already. */
    set(to, use_float(x, is_register(to) ? to : 0u, type), type);
  } else if (x == AT_NUMBER && !is_register(to)) {
    put_stack(PLAIN, wide_of(type), 0xc7u, 0u, to & ~AT_FRAME);
    with_number(4u, ITEM(MI_VALUE), 0u);
  } else if (is_register(to)) {
    get(to, x, wide_of(type));
  } else {
    set(to, use(x, RAX, wide_of(type)), type);
  }
}

RULE void item_number() {
  uint to = ITEM(MI_TO), low = ITEM(MI_X), high = ITEM(MI_Y);
  if (!is_float(item_type)) {
    uint reg = work_for(to);
    put_number(reg, low, high);
    set(to, reg, item_type);
    return;
  }
  uint made = is_register(to) ? to : 0u;
  if (low == 0u && high == 0u) {
    put_rr(PLAIN, 0u, 0x157u, made, made);
  } else {
    put_number(RAX, low, high);
    put_rr(P66, item_type == T_F64 ? 1u : 0u, 0x16eu, made, RAX);
  }
  set(to, made, item_type);
}

RULE void item_address() {
  uint to = ITEM(MI_TO), reg = work_for(to);
  find_address();
  if (absolute) {
    put_memory(PLAIN, 1u, 0x8du, reg);
  } else if (base != AT_SYMBOL && index_at == NO_INDEX && offset == 0u) {
    put_copy(1u, reg, base);
  } else if (base != AT_SYMBOL && index_at == NO_INDEX && base == reg) {
    put_with(1u, A_ADD, reg, offset);
  } else {
    put_memory(PLAIN, 1u, 0x8du, reg);
  }
  set(to, reg, T_I64);
}

RULE void item_thread() {
  uint to = ITEM(MI_TO), reg = work_for(to);
  /* The thread's own address is at the start of its data. The symbol's distance from it
   * is added. */
  put_listed(0x8bu | (1u << 12) | (1u << 14) | (reg << 16), FORM_ABSOLUTE, 0u);
  put_listed(0x81u | (1u << 12) | (reg << 20), FORM_THREAD, ITEM(MI_INDEX));
  set(to, reg, T_I64);
}

RULE void item_load() {
  uint to = ITEM(MI_TO), kind = item_detail;
  find_address();
  if (kind >= 6u) {
    uint reg = is_register(to) ? to : 0u;
    put_memory(kind == 6u ? PF3 : kind == 7u ? PF2 : PLAIN, 0u, 0x110u, reg);
    set(to, reg, item_result);
    return;
  }
  uint reg = work_for(to);
  put_memory(PLAIN, kind == 5u ? 1u : 0u,
             kind == 0u   ? 0x1b6u
             : kind == 1u ? 0x1beu
             : kind == 2u ? 0x1b7u
             : kind == 3u ? 0x1bfu
                          : 0x8bu,
             reg);
  set(to, reg, item_result);
}

RULE void item_store() {
  uint x = ITEM(MI_X), kind = item_detail;
  find_address();
  if (kind >= 4u) {
    uint type = kind == 4u ? T_F32 : kind == 5u ? T_F64 : T_V128;
    uint from = use_float(x, 0u, type);
    put_memory(kind == 4u ? PF3 : kind == 5u ? PF2 : PLAIN, 0u, 0x111u, from);
    return;
  }
  uint prefix = kind == 1u ? P66 : PLAIN, wide = kind == 3u ? 1u : 0u;
  if (x == AT_NUMBER) {
    put_memory(prefix, wide, kind == 0u ? 0xc6u : 0xc7u, 0u);
    with_number(kind == 0u ? 1u : kind == 1u ? 2u : 4u, ITEM(MI_VALUE), 0u);
  } else {
    uint from = use(x, RAX, wide);
    put_memory(prefix, wide, kind == 0u ? 0x88u : 0x89u, from);
  }
}

/* ---------- integers ---------- */

/* REG = REG OP Y, where Y is no number. */
RULE void put_alu(uint op, uint wide, uint reg, uint y) {
  put_at(PLAIN, wide, op == A_MUL ? 0x1afu : (op << 3) | 3u, reg, y);
}

RULE void item_alu() {
  uint op = item_detail, wide = wide_of(item_type);
  uint to = ITEM(MI_TO), x = ITEM(MI_X), y = ITEM(MI_Y), value = ITEM(MI_VALUE);
  uint reg = work_for(to);
  if (y == AT_MEMORY) {
    find_address();
    /* The address must stay whole until it is read. That of a symbol has no registers.
     */
    if (base != AT_SYMBOL && reg != x && (reg == base || reg == index_at)) {
      reg = RAX;
    }
  }
  if (y == AT_NUMBER) {
    if (op == A_AND && (value == 255u || value == 65535u)) {
      put_at(PLAIN, 0u, value == 255u ? 0x1b6u : 0x1b7u, reg, x);
    } else if (op == A_MUL) {
      bool small = value + 128u < 256u;
      put_at(PLAIN, wide, small ? 0x6bu : 0x69u, reg, x);
      with_number(small ? 1u : 4u, value, 0u);
    } else if (x == to && !is_register(to)) {
      bool small = value + 128u < 256u;
      put_at(PLAIN, wide, small ? 0x83u : 0x81u, op, to);
      with_number(small ? 1u : 4u, value, 0u);
      return;
    } else if (op == A_ADD && is_register(x) && x != reg) {
      put_rm(PLAIN, wide, 0x8du, reg, x, NO_INDEX, 0u, value);
    } else if (op == A_SUB && is_register(x) && x != reg && value != 0x80000000u) {
      put_rm(PLAIN, wide, 0x8du, reg, x, NO_INDEX, 0u, 0u - value);
    } else {
      get(reg, x, wide);
      put_with(wide, op, reg, value);
    }
    set(to, reg, item_type);
    return;
  }
  if (x == to && !is_register(to) && is_register(y) && op != A_MUL) {
    put_at(PLAIN, wide, (op << 3) | 1u, y, to);
    return;
  }
  if (y == reg && x != reg) {
    if (op == A_SUB) {
      /* x - y = -y + x */
      if (x == AT_NUMBER) {
        put_rr(PLAIN, wide, 0xf7u, 3u, reg);
        put_with(wide, A_ADD, reg, value);
        set(to, reg, item_type);
        return;
      }
      put_rr(PLAIN, wide, 0xf7u, 3u, reg);
      op = A_ADD;
    }
    y = x;
    x = reg;
  }
  if (op == A_ADD && is_register(x) && is_register(y) && x != reg) {
    put_rm(PLAIN, wide, 0x8du, reg, x, y, 0u, 0u);
  } else {
    get(reg, x, wide);
    put_alu(op, wide, reg, y);
  }
  set(to, reg, item_type);
}

RULE void item_alu_store() {
  uint op = item_detail, wide = wide_of(item_type), x = ITEM(MI_X);
  find_address();
  if (x == AT_NUMBER) {
    uint value = ITEM(MI_VALUE);
    bool small = value + 128u < 256u;
    put_memory(PLAIN, wide, small ? 0x83u : 0x81u, op);
    with_number(small ? 1u : 4u, value, 0u);
  } else {
    put_memory(PLAIN, wide, (op << 3) | 1u, use(x, RAX, wide));
  }
}

RULE void item_shift() {
  uint wide = wide_of(item_type), field = item_detail;
  uint to = ITEM(MI_TO), x = ITEM(MI_X), y = ITEM(MI_Y), reg = work_for(to);
  if (y == AT_NUMBER) {
    uint count = ITEM(MI_VALUE);
    if (field == 4u && count == 1u && is_register(x) && x != reg) {
      put_rm(PLAIN, wide, 0x8du, reg, x, x, 0u, 0u);
    } else {
      get(reg, x, wide);
      put_rr(PLAIN, wide, 0xc1u, field, reg);
      with_number(1u, count, 0u);
    }
  } else {
    get(RCX, y, 0u);
    get(reg, x, wide);
    put_rr(PLAIN, wide, 0xd3u, field, reg);
  }
  set(to, reg, item_type);
}

RULE void item_divide() {
  uint wide = wide_of(item_type), y = ITEM(MI_Y);
  bool is_unsigned = (item_detail & 2u) != 0u;
  if (y == AT_NUMBER) {
    get(RCX, y, wide);
    y = RCX;
  }
  get(RAX, ITEM(MI_X), wide);
  if (is_unsigned) {
    put_rr(PLAIN, 0u, 0x33u, RDX, RDX);
  } else {
    put_alone(wide, 0x99u, 0u);
  }
  put_at(PLAIN, wide, 0xf7u, is_unsigned ? 6u : 7u, y);
  set(ITEM(MI_TO), (item_detail & 1u) != 0u ? RDX : RAX, item_type);
}

RULE void item_negate(uint field) {
  uint wide = wide_of(item_type), to = ITEM(MI_TO), reg = work_for(to);
  get(reg, ITEM(MI_X), wide);
  put_rr(PLAIN, wide, 0xf7u, field, reg);
  set(to, reg, item_type);
}

/* Counts the bits of rax with only rcx and rdx to spare. */
RULE void count_bits(uint wide) {
  for (uint turn = 0u; turn < 3u; turn++) {
    uint mask = turn == 0u ? 0x55555555u : turn == 1u ? 0x33333333u : 0x0f0f0f0fu;
    put_number(RDX, mask, wide != 0u ? mask : 0u);
    put_copy(wide, RCX, RAX);
    put_rr(PLAIN, wide, 0xc1u, 5u, RCX);
    with_number(1u, 1u << turn, 0u);
    if (turn == 0u) {
      put_alu(A_AND, wide, RCX, RDX);
      put_alu(A_SUB, wide, RAX, RCX);
    } else if (turn == 1u) {
      put_alu(A_AND, wide, RCX, RDX);
      put_alu(A_AND, wide, RAX, RDX);
      put_alu(A_ADD, wide, RAX, RCX);
    } else {
      put_alu(A_ADD, wide, RAX, RCX);
      put_alu(A_AND, wide, RAX, RDX);
    }
  }
  put_number(RCX, 0x01010101u, wide != 0u ? 0x01010101u : 0u);
  put_alu(A_MUL, wide, RAX, RCX);
  put_rr(PLAIN, wide, 0xc1u, 5u, RAX);
  with_number(1u, wide != 0u ? 56u : 24u, 0u);
}

RULE void item_bits() {
  uint op = item_detail, wide = wide_of(item_type), to = ITEM(MI_TO), x = ITEM(MI_X);
  uint result = item_result, reg = work_for(to);
  if (op >= B_FLOAT_NEGATE) {
    wide = item_type == T_F64 ? 1u : 0u;
    uint sign = wide != 0u ? 63u : 31u;
    if (is_register(x)) {
      put_rr(P66, wide, 0x17eu, x, RAX);
    } else {
      get(RAX, x, wide);
    }
    /* btc or btr with the bit of the sign */
    put_rr(PLAIN, wide, 0x1bau, op == B_FLOAT_NEGATE ? 7u : 6u, RAX);
    with_number(1u, sign, 0u);
    if (op == B_COPYSIGN) {
      uint y = ITEM(MI_Y);
      if (is_register(y)) {
        put_rr(P66, wide, 0x17eu, y, RCX);
      } else {
        get(RCX, y, wide);
      }
      put_rr(PLAIN, wide, 0xc1u, 5u, RCX);
      with_number(1u, sign, 0u);
      put_rr(PLAIN, wide, 0xc1u, 4u, RCX);
      with_number(1u, sign, 0u);
      put_alu(A_OR, wide, RAX, RCX);
    }
    uint made = is_register(to) ? to : 0u;
    put_rr(P66, wide, 0x16eu, made, RAX);
    set(to, made, item_type);
    return;
  }
  if (op == B_CLZ) {
    put_at(PLAIN, wide, 0x1bdu, reg, use(x, RAX, wide));
    put_with(0u, A_XOR, reg, wide != 0u ? 63u : 31u);
  } else if (op == B_CTZ) {
    put_at(PLAIN, wide, 0x1bcu, reg, use(x, RAX, wide));
  } else if (op == B_POPCOUNT) {
    get(RAX, x, wide);
    count_bits(wide);
    reg = RAX;
  } else if (op == B_BSWAP) {
    get(reg, x, wide);
    put_alone(wide, 0x1c8u, reg);
  } else if (op == B_BSWAP16) {
    get(reg, x, 0u);
    put_rr(P66, 0u, 0xc1u, 0u, reg);
    with_number(1u, 8u, 0u);
    put_rr(PLAIN, 0u, 0x1b7u, reg, reg);
  } else {
    uint y = ITEM(MI_Y);
    if (y == AT_NUMBER) {
      get(RCX, y, wide);
      y = RCX;
    }
    get(RAX, x, wide);
    put_at(PLAIN, wide, 0xf7u, op == B_HIGH ? 5u : 4u, y);
    reg = RDX;
  }
  set(to, reg, result);
}

/* ---------- comparisons ---------- */

/* The flags of a comparison for each MC_. Floats compare less and less-or-equal in
 * reverse, because only greater and greater-or-equal are false without an order. */
RULE uint condition_of(uint which, bool floats) {
  switch (which) {
  case 0u:
    return CC_E;
  case 1u:
    return CC_NE;
  case 2u:
    return floats ? CC_A : CC_L;
  case 3u:
    return floats ? CC_AE : CC_LE;
  case 4u:
    return floats ? CC_A : CC_G;
  case 5u:
    return floats ? CC_AE : CC_GE;
  case 6u:
    return CC_B;
  case 7u:
    return CC_BE;
  case 8u:
    return CC_A;
  default:
    return CC_AE;
  }
}

RULE bool is_test() {
  return ((ITEM(MI_KIND) >> MI_FLAG_SHIFT) & FLAG_TEST) != 0u;
}

/* Sets the flags for X and Y of this item and returns the condition for its MC_. */
RULE uint put_compare() {
  uint x = ITEM(MI_X), y = ITEM(MI_Y), value = ITEM(MI_VALUE), type = item_type;
  uint which = item_detail;
  if (is_float(type)) {
    bool reverse = which == 2u || which == 3u;
    if (y == AT_MEMORY) {
      find_address();
    }
    uint left = reverse ? y : x, right = reverse ? x : y;
    put_at(type == T_F64 ? P66 : PLAIN, 0u, 0x12eu, use_float(left, 0u, type), right);
    return condition_of(which, true);
  }
  if (((ITEM(MI_KIND) >> MI_FLAG_SHIFT) & FLAG_BYTE) != 0u) {
    find_address();
    if (y == AT_MEMORY) {
      put_memory(PLAIN, 0u, is_test() ? 0x84u : 0x3au, use(x, RAX, 0u));
    } else {
      put_at(PLAIN, 0u, is_test() ? 0xf6u : 0x80u, is_test() ? 0u : 7u, AT_MEMORY);
      with_number(1u, value, 0u);
    }
    return condition_of(which, false);
  }
  uint wide = wide_of(type);
  if (is_test()) {
    if (y == AT_NUMBER) {
      if (value < 256u && x < 4u) {
        put_rr(PLAIN, 0u, 0xf6u, 0u, x);
        with_number(1u, value, 0u);
      } else {
        /* A positive number tests the same bits in the lower half. */
        put_at(PLAIN, value < 0x80000000u ? 0u : wide, 0xf7u, 0u, x);
        with_number(4u, value, 0u);
      }
    } else if (is_register(y)) {
      put_at(PLAIN, wide, 0x85u, y, x);
    } else {
      put_at(PLAIN, wide, 0x85u, use(x, RAX, wide), y);
    }
    return condition_of(which, false);
  }
  if (x == AT_MEMORY || y == AT_MEMORY) {
    find_address();
  }
  if (y == AT_NUMBER) {
    if (value == 0u && is_register(x)) {
      put_rr(PLAIN, wide, 0x85u, x, x);
    } else {
      bool small = value + 128u < 256u;
      put_at(PLAIN, wide, small ? 0x83u : 0x81u, 7u, x);
      with_number(small ? 1u : 4u, value, 0u);
    }
  } else if (is_register(x)) {
    put_at(PLAIN, wide, 0x3bu, x, y);
  } else if (is_register(y)) {
    put_at(PLAIN, wide, 0x39u, y, x);
  } else {
    get(RAX, x, wide);
    put_at(PLAIN, wide, 0x3bu, RAX, y);
  }
  return condition_of(which, false);
}

/* Equality of floats is in two flags. */
RULE bool in_two_flags() {
  return is_float(item_type) && item_detail < 2u;
}

RULE void item_compare() {
  uint to = ITEM(MI_TO), cc = put_compare();
  put_rr(PLAIN, 0u, 0x190u | cc, 0u, RAX);
  if (in_two_flags()) {
    /* Equal also needs an order, and unequal is true without one. */
    put_rr(PLAIN, 0u, 0x190u | (item_detail == 0u ? CC_NP : CC_P), 0u, RCX);
    put_rr(PLAIN, 0u, item_detail == 0u ? 0x23u : 0x0bu, RAX, RCX);
  }
  uint reg = work_for(to);
  put_rr(PLAIN, 0u, 0x1b6u, reg, RAX);
  set(to, reg, T_I32);
}

/* A jump to item TO. machine_shrink finds out whether it can be short. */
RULE void put_jump(uint cc) {
  uint near = notes[item_at] & (NOTE_NEAR | NOTE_NOTHING);
  if (near != NOTE_NOTHING) {
    put_listed(jump_opcode(cc, near != 0u), near != 0u ? FORM_NEAR : FORM_GOTO,
               ITEM(MI_TO));
    saving += cc == CC_ALWAYS ? 3u : 4u;
  }
}

/* Instructions that do nothing, as few as possible. */
RULE void item_pad() {
  uint left = mode == MODE_WRITE ? sizes[item_at + 1u] - sizes[item_at] : MOST_PAD;
  while (left != 0u) {
    uint bytes = left < 8u ? left : 8u;
    uint word = bytes == 1u   ? 0x90u
                : bytes == 2u ? 0x9066u
                : bytes == 3u ? 0x001f0fu
                : bytes == 4u ? 0x401f0fu
                : bytes == 5u ? 0x441f0fu
                : bytes == 6u ? 0x441f0f66u
                : bytes == 7u ? 0x801f0fu
                              : 0x841f0fu;
    put_listed(0u, FORM_BYTES, 0u);
    with_number(bytes < 4u ? bytes : 4u, word, 0u);
    if (bytes > 4u) {
      put_listed(0u, FORM_BYTES, 0u);
      with_number(bytes - 4u, 0u, 0u);
    }
    left -= bytes;
  }
}

RULE void item_branch() {
  uint cc = put_compare();
  if (!in_two_flags()) {
    /* A condition and the next one are opposites. */
    put_jump((ITEM(MI_KIND) >> MI_FLAG_SHIFT & FLAG_NOT) != 0u ? cc ^ 1u : cc);
  } else if (item_detail == 0u) {
    put_skip(CC_P, 0u);
    put_jump(CC_E);
    put_label(0u);
  } else {
    put_jump(CC_NE);
    put_jump(CC_P);
  }
}

/* TO = the comparison ? BASE : INDEX */
RULE void item_select() {
  uint to = ITEM(MI_TO), yes = ITEM(MI_BASE), no = ITEM(MI_INDEX), type = item_result;
  uint cc = put_compare();
  /* Moves leave the flags alone. */
  if (is_float(type)) {
    get_float(1u, yes, type);
    if (in_two_flags()) {
      put_skip(item_detail == 0u ? CC_P : CC_NE, item_detail == 0u ? 1u : 0u);
      if (item_detail == 1u) {
        put_skip(CC_P, 0u);
        put_label(1u);
      } else {
        put_skip(CC_E, 0u);
        put_label(1u);
      }
    } else {
      put_skip(cc, 0u);
    }
    get_float(1u, no, type);
    put_label(0u);
    set(to, 1u, type);
    return;
  }
  uint wide = wide_of(type);
  put_at(PLAIN, wide, 0x8bu, RDX, no);
  if (!in_two_flags()) {
    put_at(PLAIN, wide, 0x140u | cc, RDX, yes);
  } else if (item_detail == 1u) {
    put_at(PLAIN, wide, 0x140u | CC_NE, RDX, yes);
    put_at(PLAIN, wide, 0x140u | CC_P, RDX, yes);
  } else {
    put_at(PLAIN, wide, 0x8bu, RCX, no);
    put_at(PLAIN, wide, 0x140u | CC_E, RDX, yes);
    put_rr(PLAIN, wide, 0x140u | CC_P, RDX, RCX);
  }
  set(to, RDX, type);
}

/* ---------- floats ---------- */

RULE void item_float() {
  uint type = item_type, op = 0x150u | item_detail;
  uint to = ITEM(MI_TO), x = ITEM(MI_X), y = ITEM(MI_Y);
  uint reg = is_register(to) ? to : 0u;
  uint prefix =
      item_detail == F_AND || item_detail == F_XOR ? PLAIN : float_prefix(type);
  if (y == AT_MEMORY) {
    find_address();
  }
  if (item_detail == F_SQRT) {
    put_at(prefix, 0u, op, reg, y);
  } else {
    if (y == reg && x != reg) {
      if (item_detail == F_ADD || item_detail == F_MUL) {
        y = x;
        x = reg;
      } else {
        reg = 0u;
      }
    }
    get_float(reg, x, type);
    put_at(prefix, 0u, op, reg, y);
  }
  set(to, reg, type);
}

/* The unsigned number of 64 bits in rax as a float in xmm0. */
RULE void convert_unsigned(uint prefix) {
  put_rr(PLAIN, 1u, 0x85u, RAX, RAX);
  put_skip(CC_S, 0u);
  put_rr(prefix, 1u, 0x12au, 0u, RAX);
  put_skip(CC_ALWAYS, 1u);
  put_label(0u);
  /* Halve it, keep the bit that rounding needs, and double the result. */
  put_copy(1u, RCX, RAX);
  put_rr(PLAIN, 1u, 0xd1u, 5u, RAX);
  put_with(0u, A_AND, RCX, 1u);
  put_rr(PLAIN, 1u, 0x0bu, RAX, RCX);
  put_rr(prefix, 1u, 0x12au, 0u, RAX);
  put_rr(prefix, 0u, 0x158u, 0u, 0u);
  put_label(1u);
}

/* The float in xmm0 as an unsigned number of 64 bits in rax. */
RULE void convert_to_unsigned(uint type) {
  uint prefix = float_prefix(type), wide = type == T_F64 ? 1u : 0u;
  put_number(RCX, wide != 0u ? 0u : 0x5f000000u, wide != 0u ? 0x43e00000u : 0u);
  put_rr(P66, wide, 0x16eu, 1u, RCX);
  put_rr(wide != 0u ? P66 : PLAIN, 0u, 0x12eu, 0u, 1u);
  put_skip(CC_AE, 0u);
  put_rr(prefix, 1u, 0x12cu, RAX, 0u);
  put_skip(CC_ALWAYS, 1u);
  put_label(0u);
  put_rr(prefix, 0u, 0x15cu, 0u, 1u);
  put_rr(prefix, 1u, 0x12cu, RAX, 0u);
  put_rr(PLAIN, 1u, 0x1bau, 7u, RAX);
  with_number(1u, 63u, 0u);
  put_label(1u);
}

RULE void item_convert() {
  uint from = item_type, result = item_result, how = item_detail;
  uint to = ITEM(MI_TO), x = ITEM(MI_X), reg = work_for(to);
  uint made = is_register(to) ? to : 0u;
  if (how == 0u || how == 5u) {
    put_at(PLAIN, 1u, 0x63u, reg, x);
  } else if (how <= 2u) {
    /* The low half. The upper one becomes clear. */
    if (is_register(x)) {
      put_rr(PLAIN, 0u, 0x8bu, reg, x);
    } else {
      get(reg, x, 0u);
    }
  } else if (how <= 4u) {
    put_at(PLAIN, wide_of(from), how == 3u ? 0x1beu : 0x1bfu, reg, x);
  } else if (how == 6u || (how == 7u && from == T_I32)) {
    uint source = x;
    if (how == 7u) {
      /* An unsigned word is a positive number of 64 bits. Its upper half in a register
       * can be anything. */
      source = RAX;
      if (is_register(x)) {
        put_rr(PLAIN, 0u, 0x8bu, RAX, x);
      } else {
        get(RAX, x, 0u);
      }
    }
    put_rr(PLAIN, 0u, 0x157u, made, made);
    put_at(float_prefix(result), how == 7u || from == T_I64 ? 1u : 0u, 0x12au, made,
           source);
    set(to, made, result);
    return;
  } else if (how == 7u) {
    get(RAX, x, 1u);
    convert_unsigned(float_prefix(result));
    set(to, 0u, result);
    return;
  } else if (how == 8u || (how == 9u && result == T_I32)) {
    put_at(float_prefix(from), how == 9u || result == T_I64 ? 1u : 0u, 0x12cu, reg, x);
    if (how == 9u) {
      put_rr(PLAIN, 0u, 0x8bu, reg, reg);
    }
  } else if (how == 9u) {
    get_float(0u, x, from);
    convert_to_unsigned(from);
    reg = RAX;
  } else if (how == 10u) {
    put_at(float_prefix(from), 0u, 0x15au, made, x);
    set(to, made, result);
    return;
  } else if (is_float(from)) {
    uint wide = wide_of(result);
    if (is_register(x)) {
      put_rr(P66, wide, 0x17eu, x, reg);
    } else {
      get(reg, x, wide);
    }
  } else {
    put_at(P66, wide_of(from), 0x16eu, made, x);
    set(to, made, result);
    return;
  }
  set(to, reg, result);
}

/* ---------- with the carry or for other threads ---------- */

/* TO = X + - * Y, and BASE = 1 if that wraps. */
RULE void item_overflow() {
  uint op = item_detail, wide = wide_of(item_type), y = ITEM(MI_Y);
  uint product = op % 3u == 2u ? 1u : 0u;
  if (y == AT_NUMBER) {
    get(RCX, y, wide);
    y = RCX;
  }
  get(RAX, ITEM(MI_X), wide);
  if (op == 5u) {
    put_at(PLAIN, wide, 0xf7u, 4u, y);
  } else {
    put_alu(product != 0u ? A_MUL : op % 3u == 0u ? A_ADD : A_SUB, wide, RAX, y);
  }
  put_rr(PLAIN, 0u, 0x190u | (op < 3u || op == 5u ? CC_O : CC_B), 0u, RCX);
  put_rr(PLAIN, 0u, 0x1b6u, RCX, RCX);
  set(ITEM(MI_TO), RAX, item_type);
  set(ITEM(MI_BASE), RCX, T_I32);
}

RULE void item_atomic() {
  uint op = item_detail & 15u, size = item_detail >> 4, x = ITEM(MI_X);
  uint wide = size == 3u ? 1u : 0u, prefix = size == 1u ? P66 : PLAIN;
  uint low = size == 0u ? 0u : 1u;
  find_address();
  if (op == 0u) {
    put_memory(PLAIN, wide, size == 0u ? 0x1b6u : size == 1u ? 0x1b7u : 0x8bu, RAX);
  } else if (op <= 2u) {
    get(RAX, x, wide);
    put_memory(prefix, wide, 0x86u | low, RAX);
  } else if (op <= 4u) {
    get(RAX, x, wide);
    if (op == 4u) {
      put_rr(PLAIN, wide, 0xf7u, 3u, RAX);
    }
    put_memory(prefix, wide, 0x1c0u | low, RAX);
    with_lock();
  } else {
    if (base != RCX || index_at != NO_INDEX || offset != 0u || absolute) {
      put_memory(PLAIN, 1u, 0x8du, RCX);
    }
    if (op == 8u) {
      get(RAX, ITEM(MI_Y), wide);
      get(RDX, x, wide);
      put_rm(prefix, wide, 0x1b0u | low, RDX, RCX, NO_INDEX, 0u, 0u);
      with_lock();
    } else {
      put_rm(PLAIN, wide,
             size == 0u   ? 0x1b6u
             : size == 1u ? 0x1b7u
                          : 0x8bu,
             RAX, RCX, NO_INDEX, 0u, 0u);
      put_label(0u);
      get(RDX, x, wide);
      put_alu(op == 5u ? A_AND : op == 6u ? A_OR : A_XOR, wide, RDX, RAX);
      put_rm(prefix, wide, 0x1b0u | low, RDX, RCX, NO_INDEX, 0u, 0u);
      with_lock();
      put_skip(CC_NE, 0u);
    }
  }
  if (ITEM(MI_TO) != AT_NONE) {
    if (size < 2u) {
      put_rr(PLAIN, 0u, size == 0u ? 0x1b6u : 0x1b7u, RAX, RAX);
    }
    set(ITEM(MI_TO), RAX, wide != 0u ? T_I64 : T_I32);
  }
}

/* ---------- structs ---------- */

/* Copies SIZE bytes, 1 to 16, by way of xmm0 or rax. */
RULE void copy_piece(uint size, uint from, uint from_offset, uint done) {
  bool big = size >= 8u;
  uint prefix = size == 2u ? P66 : PLAIN;
  if (size == 16u) {
    put_rm(PLAIN, 0u, 0x110u, 0u, from, NO_INDEX, 0u, from_offset + done);
    put_rm(PLAIN, 0u, 0x111u, 0u, base, NO_INDEX, 0u, offset + done);
    return;
  }
  put_rm(PLAIN, big ? 1u : 0u,
         size == 1u   ? 0x1b6u
         : size == 2u ? 0x1b7u
                      : 0x8bu,
         RAX, from, NO_INDEX, 0u, from_offset + done);
  put_rm(prefix, big ? 1u : 0u, size == 1u ? 0x88u : 0x89u, RAX, base, NO_INDEX, 0u,
         offset + done);
}

/* The largest piece for the rest of a struct. */
RULE uint piece_for(uint rest) {
  return rest >= 16u ? 16u : rest >= 8u ? 8u : rest >= 4u ? 4u : rest >= 2u ? 2u : 1u;
}

RULE void item_copy() {
  uint size = ITEM(MI_VALUE), from = ITEM(MI_X), done = 0u;
  base = ITEM(MI_BASE);
  offset = ITEM(MI_OFFSET);
  if (!is_register(base)) {
    put_stack(PLAIN, 1u, 0x8bu, RCX, base & ~AT_FRAME);
    base = RCX;
  }
  from = use(from, RDX, 1u);
  while (done < size) {
    uint piece = piece_for(size - done);
    copy_piece(piece, from, ITEM(MI_Y), done);
    done += piece;
  }
}

RULE void item_clear() {
  uint size = ITEM(MI_VALUE), done = 0u;
  base = ITEM(MI_BASE);
  offset = ITEM(MI_OFFSET);
  if (!is_register(base)) {
    put_stack(PLAIN, 1u, 0x8bu, RCX, base & ~AT_FRAME);
    base = RCX;
  }
  if (size >= 16u) {
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  }
  while (done < size) {
    uint piece = piece_for(size - done);
    if (piece == 16u) {
      put_rm(PLAIN, 0u, 0x111u, 0u, base, NO_INDEX, 0u, offset + done);
    } else {
      put_rm(piece == 2u ? P66 : PLAIN, piece == 8u ? 1u : 0u,
             piece == 1u ? 0xc6u : 0xc7u, 0u, base, NO_INDEX, 0u, offset + done);
      with_number(piece > 4u ? 4u : piece, 0u, 0u);
    }
    done += piece;
  }
}

/* ---------- vectors ---------- */

RULE void item_vector() {
  uint op = item_detail, to = ITEM(MI_TO), x = ITEM(MI_X), y = ITEM(MI_Y);
  uint value = ITEM(MI_VALUE), made = is_register(to) ? to : 0u;
  if (op <= 1u || op == 30u) {
    put_at(P66, op == 30u ? 1u : 0u, 0x16eu, 0u, x);
    if (op == 0u) {
      put_rr(P66, 0u, 0x160u, 0u, 0u);
      put_rr(PF2, 0u, 0x170u, 0u, 0u);
      with_number(1u, 0u, 0u);
    }
    put_rr(P66, 0u, 0x170u, made, 0u);
    with_number(1u, op == 30u ? 0x44u : 0u, 0u);
  } else if (op == 2u) {
    put_rr(PLAIN, 0u, 0x157u, made, made);
  } else if (op == 9u || op == 36u) {
    uint reg = work_for(to), source = use_float(x, 0u, T_V128);
    if (op == 9u) {
      put_rr(P66, 0u, 0x1d7u, reg, source);
    } else {
      put_rr(P66, 0u, 0x17eu, source, reg);
    }
    set(to, reg, T_I32);
    return;
  } else if (op == 10u || op == 28u || op == 29u) {
    /* A float is the lowest lane of its register. */
    put_rr(P66, 0u, 0x170u, made,
           use_float(x, 0u,
                     op == 10u   ? T_V128
                     : op == 28u ? T_F32
                                 : T_F64));
    with_number(1u, op == 10u ? value : op == 28u ? 0u : 0x44u, 0u);
  } else if (op == 39u) {
    put_rr(P66, 0u, 0x151u, made, use_float(x, 0u, T_V128));
  } else {
    /* The third operand of sha256rnds2 is always xmm0. */
    if (op == 15u) {
      get_float(0u, ITEM(MI_BASE), T_V128);
    }
    if (is_register(to) && y == to &&
        ((op >= 3u && op <= 8u) || op == 18u || op == 20u || op == 22u || op == 24u ||
         op == 32u || op == 35u)) {
      y = x;
      x = to;
    }
    if (!is_register(to) || (y == to && x != to)) {
      made = 1u;
    }
    get_float(made, x, op == 31u ? T_F64 : T_V128);
    uint other = use_float(y, 2u, op == 31u ? T_F64 : T_V128);
    bool sha = op >= 15u && op <= 17u;
    put_rr(sha || (op >= 18u && op <= 21u) ? PLAIN : P66, 0u,
           op == 3u                 ? 0x174u
           : op == 4u               ? 0x1ebu
           : op == 5u               ? 0x1dbu
           : op == 6u               ? 0x1efu
           : op == 7u               ? 0x1feu
           : op == 8u               ? 0x1d4u
           : op == 11u              ? 0x200u
           : op == 12u              ? 0x30fu
           : op == 13u              ? 0x16cu
           : op == 14u              ? 0x16du
           : op == 15u              ? 0x2cbu
           : op == 16u              ? 0x2ccu
           : op == 17u              ? 0x2cdu
           : op == 26u              ? 0x1fau
           : op == 27u              ? 0x1fbu
           : op == 31u              ? 0x114u
           : op == 40u              ? 0x115u
           : op == 41u              ? 0x1c2u
           : op == 32u              ? 0x1fcu
           : op == 33u              ? 0x1f8u
           : op == 34u              ? 0x164u
           : op == 35u              ? 0x1f6u
           : op == 18u || op == 22u ? 0x158u
           : op == 19u || op == 23u ? 0x15cu
           : op == 20u || op == 24u ? 0x159u
                                    : 0x15eu,
           made, other);
    if (op == 12u || op == 41u) {
      with_number(1u, value, 0u);
    }
  }
  set(to, made, T_V128);
}

/* ---------- calls and control flow ---------- */

RULE void item_head() {
  uint saved = ITEM(MI_X), frame = ITEM(MI_VALUE);
  for (uint reg = 0u; reg < 16u; reg++) {
    if (((saved >> reg) & 1u) != 0u) {
      put_alone(0u, 0x50u, reg);
    }
  }
  if (frame != 0u) {
    put_with(1u, A_SUB, RSP, frame);
  }
  if (frame_register == RBP) {
    put_copy(1u, RBP, RSP);
  }
}

RULE void item_return() {
  uint saved = ITEM(MI_X), frame = ITEM(MI_VALUE);
  if (frame_register == RBP) {
    put_rm(PLAIN, 1u, 0x8du, RSP, RBP, NO_INDEX, 0u, frame);
  } else if (frame != 0u) {
    put_with(1u, A_ADD, RSP, frame);
  }
  for (uint k = 0u; k < 16u; k++) {
    uint reg = 15u - k;
    if (((saved >> reg) & 1u) != 0u) {
      put_alone(0u, 0x58u, reg);
    }
  }
  put_alone(0u, 0xc3u, 0u);
}

RULE void item_table() {
  uint x = ITEM(MI_X), flags = ITEM(MI_KIND) >> MI_FLAG_SHIFT;
  if (!is_register(x) || (flags & FLAG_NARROW) == 0u) {
    put_at(PLAIN, 0u, 0x8bu, RAX, x);
    x = RAX;
  }
  if ((flags & FLAG_ABSOLUTE) != 0u) {
    put_listed(0xffu | (4u << 16) | (x << 24), FORM_FIXED, ITEM(MI_OFFSET));
    list[LIST_WORDS * list_count - 1u] = 3u | 4u;
    return;
  }
  uint table = x == RCX ? RAX : RCX, to = RAX + RCX - table;
  put_listed(0x8du | (1u << 12) | (table << 16), FORM_ITEM, ITEM(MI_TO));
  put_rm(PLAIN, 1u, 0x63u, to, table, x, 2u, 0u);
  put_rr(PLAIN, 1u, 0x03u, to, table);
  put_rr(PLAIN, 0u, 0xffu, 4u, to);
}

/* Saves the registers of this stack at [rdi] and goes on with the stack rsi. */
RULE void item_switch_stack() {
  for (uint k = 0u; k < 6u; k++) {
    uint reg = k == 0u ? RBP : k == 1u ? RBX : k + 10u;
    put_alone(0u, 0x50u, reg);
  }
  put_rm(PLAIN, 1u, 0x89u, RSP, RDI, NO_INDEX, 0u, 0u);
  put_rr(PLAIN, 1u, 0x8bu, RSP, RSI);
  for (uint k = 0u; k < 6u; k++) {
    uint reg = k == 5u ? RBP : k == 4u ? RBX : 15u - k;
    put_alone(0u, 0x58u, reg);
  }
  put_alone(0u, 0xc3u, 0u);
}

RULE void item_allocate() {
  uint to = ITEM(MI_TO), below = ITEM(MI_Y), out_bytes = ITEM(MI_VALUE);
  get(RAX, below == AT_NONE ? RBP : below, 1u);
  put_alu(A_SUB, 1u, RAX, use(ITEM(MI_X), RCX, 1u));
  put_with(1u, A_AND, RAX, 0xfffffff0u);
  put_rm(PLAIN, 1u, 0x8du, RSP, RAX, NO_INDEX, 0u, 0u - out_bytes);
  set(to, RAX, T_I64);
}

RULE void list_item() {
  switch (ITEM(MI_KIND) & 255u) {
  case K_NOTHING:
    break;
  case K_HEAD:
    item_head();
    break;
  case K_RETURN:
    item_return();
    break;
  case K_MOVE:
    item_move();
    break;
  case K_NUMBER:
    item_number();
    break;
  case K_ADDRESS:
    item_address();
    break;
  case K_LOAD:
    item_load();
    break;
  case K_STORE:
    item_store();
    break;
  case K_ALU:
    item_alu();
    break;
  case K_ALU_STORE:
    item_alu_store();
    break;
  case K_SHIFT:
    item_shift();
    break;
  case K_DIVIDE:
    item_divide();
    break;
  case K_NEGATE:
    item_negate(3u);
    break;
  case K_INVERT:
    item_negate(2u);
    break;
  case K_COMPARE:
    item_compare();
    break;
  case K_BRANCH:
    item_branch();
    break;
  case K_SELECT:
    item_select();
    break;
  case K_FLOAT:
    item_float();
    break;
  case K_CONVERT:
    item_convert();
    break;
  case K_BITS:
    item_bits();
    break;
  case K_OVERFLOW:
    item_overflow();
    break;
  case K_ATOMIC:
    item_atomic();
    break;
  case K_FENCE:
    put_rr(PLAIN, 0u, 0x1aeu, 6u, 0u); /* mfence */
    break;
  case K_PAUSE:
    put_alone(0u, 0x90u, 0u);
    list[LIST_WORDS * (list_count - 1u)] |= PF3 << 10;
    break;
  case K_TRAP:
    put_alone(0u, 0x10bu, 0u);
    break;
  case K_JUMP:
    put_jump(CC_ALWAYS);
    break;
  case K_CALL:
    put_listed(0xe8u, FORM_GOTO, ITEM(MI_TO));
    break;
  case K_CALL_SYMBOL:
    put_listed(0xe8u, FORM_CALL, ITEM(MI_INDEX));
    break;
  case K_CALL_VALUE:
    put_at(PLAIN, 0u, 0xffu, 2u, ITEM(MI_X));
    break;
  case K_TABLE:
    item_table();
    break;
  case K_WORD:
    if ((ITEM(MI_KIND) >> MI_FLAG_SHIFT & FLAG_ABSOLUTE) != 0u) {
      put_listed(0u, FORM_ADDRESS, ITEM(MI_OFFSET));
      break;
    }
    put_listed(0u, FORM_BYTES, 0u);
    with_number(4u, sizes[ITEM(MI_TO)] - sizes[ITEM(MI_X)], 0u);
    break;
  case K_COPY:
    item_copy();
    break;
  case K_CLEAR:
    item_clear();
    break;
  case K_THREAD:
    item_thread();
    break;
  case K_VECTOR:
    item_vector();
    break;
  case K_SWITCH_STACK:
    item_switch_stack();
    break;
  case K_ALLOCATE:
    item_allocate();
    break;
  case K_PAD:
    item_pad();
    break;
  default:
    atomicOr(notes[item_at], NOTE_ERROR);
    break;
  }
}

RULE void machine_item(uint i) {
  bool write = mode == MODE_WRITE;
  item_at = i;
  item_first = i * MI_WORDS;
  uint head = ITEM(MI_KIND);
  item_type = (head >> MI_TYPE_SHIFT) & 7u;
  item_result = (head >> MI_RESULT_SHIFT) & 7u;
  item_detail = (head >> MI_DETAIL_SHIFT) & 63u;
  frame_register = ((head >> MI_FLAG_SHIFT) & FLAG_RBP) != 0u ? RBP : RSP;
  saving = 0u;
  list_count = 0u;
  place = write ? sizes[i] : 0u;
  list_item();
  machine_encode(write);
  if (!write) {
    new_sizes[i] = place;
    if (saving != 0u) {
      atomicOr(notes[i], saving << NOTE_SAVED_SHIFT);
    }
  }
}

/* The sizes once more, with short jumps. Everything only comes closer by them. */
RULE void machine_shrink(uint i) {
  uint bytes = sizes[i + 1u] - sizes[i], saved = (notes[i] >> NOTE_SAVED_SHIFT) & 255u;
  if (saved != 0u) {
    uint target = items[i * MI_WORDS + MI_TO];
    uint apart =
        target > i ? sizes[target] - sizes[i + 1u] : sizes[i + 1u] - sizes[target];
    if ((items[i * MI_WORDS + MI_KIND] & 255u) == K_JUMP && target > i && apart == 0u) {
      atomicOr(notes[i], NOTE_NOTHING);
      bytes = 0u;
    } else if (apart <= 112u) {
      atomicOr(notes[i], NOTE_NEAR);
      bytes -= saved;
    }
  }
  new_sizes[i] = bytes;
}
