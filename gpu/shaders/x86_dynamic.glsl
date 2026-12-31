/* The machine code of functions with dynamic values. x86_rules.glsl includes this.
 *
 * Every register of such a function is a value in its frame, a tag and eight bytes,
 * because the garbage collector and the runtime's functions find it there. Numbers,
 * tests, copies and calls have code of their own. It checks the tags, and whatever does
 * not fit goes aside to the function that the interpreter uses for the operation, as all
 * other operations do from the start.
 *
 * Pure leaves use a private register array and keep the result pointer in rbx.
 * Otherwise rbx holds the context. rbp points 128 bytes into the array so sixteen of
 * the registers are near, r12 the locals, r13 the arguments, r14 the strings of the image and r15
 * the linear memory if the function uses it. An operation leaves the eight bytes of its
 * result in xmm0, where the next one finds them. */

#define TO_OF(i) (items[(i)*ITEM_WORDS + ITEM_TO])
#define X_OF(i) (items[(i)*ITEM_WORDS + ITEM_X])

uint tag_place(uint r) { return 16u * r - 128u; }

uint value_place(uint r) { return 16u * r - 120u; }

/* Whether the plan knows that operand K has the tag that the operation needs. */
bool is_known(uint k) { return has_operand(k); }

bool is_pooled(uint operand) { return (operand & POOLED) != 0u; }

/* Whether KIND leaves xmm0 as it was. */
bool spares_value(uint kind) {
  return kind == KIND_VALUE || kind == KIND_STRING || kind == KIND_EMPTY;
}

/* Whether xmm0 has the eight bytes of register R when item I starts. */
bool is_ready(uint i, uint r) {
  uint j = i;
  for (uint n = 0u; n < 6u; n++) {
    if (labels[j] != 0u) {
      return false;
    }
    j--;
    uint kind = KIND_OF(j);
    if (kind == KIND_EMPTY && r - X_OF(j) < items[j * ITEM_WORDS + ITEM_Y]) {
      return false;
    }
    if (!spares_value(kind)) {
      return TO_OF(j) == r && kind > KIND_START && kind != KIND_HELPER &&
             kind != KIND_CALL_VALUE && kind != KIND_CALL_ID;
    }
    if (TO_OF(j) == r) {
      return false;
    }
  }
  return false;
}

/* An instruction whose operand is the eight bytes of OPERAND. */
void put_value(uint prefix, uint wide, uint op, uint reg, uint operand) {
  if (is_pooled(operand)) {
    put_listed(op | (prefix << 9) | (wide << 11) | (reg << 12), FORM_PLACE,
               data_base + (operand & ~POOLED), 0u);
  } else {
    put_rm(prefix, wide, op, reg, RBP, NO_INDEX, value_place(operand));
  }
}

/* Loads the eight bytes of OPERAND into an xmm register. */
void load_value(uint xmm, uint operand) {
  if (is_ready(item_at, operand)) {
    if (xmm != 0u) {
      put_rr(PLAIN, 0u, 0x128u, xmm, 0u);
    }
  } else {
    put_value(PF2, 0u, 0x110u, xmm, operand);
  }
}

void store_tag(uint r, uint tag) {
  put_rm(PLAIN, 0u, 0xc7u, 0u, RBP, NO_INDEX, tag_place(r));
  with_number(4u, tag);
}

/* The result is the eight bytes in xmm0. */
void store_result(uint tag) {
  store_tag(ITEM(ITEM_TO), tag);
  put_value(PF2, 0u, 0x111u, 0u, ITEM(ITEM_TO));
}

/* The result is the value at BASE + OFFSET. The two halves of a value were often written
 * apart a moment ago, and the processor waits for both when one load wants them. */
void copy_from(uint base, uint offset) {
  uint to = ITEM(ITEM_TO);
  put_rm(PLAIN, 0u, 0x8bu, RCX, base, NO_INDEX, offset);
  put_rm(PF2, 0u, 0x110u, 0u, base, NO_INDEX, offset + 8u);
  put_rm(PLAIN, 0u, 0x89u, RCX, RBP, NO_INDEX, tag_place(to));
  put_value(PF2, 0u, 0x111u, 0u, to);
}

/* Stores operand X at BASE + OFFSET. DETAIL is its tag if the plan knows it. */
void copy_to(uint base, uint offset) {
  uint x = ITEM(ITEM_X), tag = DETAIL_OF(item_at);
  load_value(0u, x);
  if (tag != TAG_UNKNOWN) {
    put_rm(PLAIN, 0u, 0xc7u, 0u, base, NO_INDEX, offset);
    with_number(4u, tag);
  } else {
    put_rm(PLAIN, 0u, 0x8bu, RCX, RBP, NO_INDEX, tag_place(x));
    put_rm(PLAIN, 0u, 0x89u, RCX, base, NO_INDEX, offset);
  }
  put_rm(PF2, 0u, 0x111u, 0u, base, NO_INDEX, offset + 8u);
}

/* ---------- the runtime's functions ---------- */

void call_helper(uint which) { put_call(CODE_HELPERS + HELPER_BYTES * which); }

/* Tells the runtime the line of item J, for an error or a trace. */
void put_line(uint j) {
  uint line = items[j * ITEM_WORDS + ITEM_LINE] & LINE_MASK;
  if (line != 0u) {
    put_rm(PLAIN, 0u, 0xc7u, 0u, RBX, NO_INDEX, CONTEXT_LINE);
    with_number(4u, line);
  }
}

/* Does item J with the function that the interpreter uses. */
void put_helper(uint j) {
  put_line(j);
  put_listed(0x8du | (1u << 11) | (RSI << 12), FORM_PLACE,
             data_base + items[j * ITEM_WORDS + ITEM_DATA], 0u);
  call_helper(items[j * ITEM_WORDS + ITEM_LINE] >> HELPER_SHIFT);
}

void goto_item(uint cc, uint target) {
  put_listed(jump_opcode(cc, FORM_GOTO), FORM_GOTO, code_base + sizes[target], 0u);
}

/* A null context means this invocation owns only private registers. Stop
 * before a helper can observe a frame, poll or change program state. */
void require_frame() {
  uint retry = items[FUNCTION_FIELD(item_of, FUNCTION_HEAD) * ITEM_WORDS + ITEM_Z];
  if (retry != 0u) {
    put_rr(PLAIN, 1u, 0x85u, RBX, RBX);
    goto_item(CC_E, retry);
  }
}

/* The way aside of an operation with a result, from label 0 back to label 1. */
void put_general() {
  put_label(1u);
  side = 1u;
  put_label(0u);
  require_frame();
  if ((KIND_OF(item_at) == KIND_UNIT || KIND_OF(item_at) == KIND_LENGTH) &&
      ITEM(ITEM_Z) != 0u) {
    put_listed(0x8du | (1u << 11) | (RSI << 12), FORM_PLACE,
               data_base + ITEM(ITEM_Z), 0u);
    call_helper(DETAIL_OF(item_at));
  }
  put_helper(item_at);
  if (ITEM(ITEM_TO) != NO_REGISTER) {
    put_value(PF2, 0u, 0x110u, 0u, ITEM(ITEM_TO));
    if (KIND_OF(item_at) == KIND_CHANGE) {
      /* Match the integer register left by the inline checked conversion. */
      put_rr(PF2, 1u, 0x12cu, RAX, 0u);
    }
  }
  put_back(1u);
}

/* Goes aside unless register R has TAG. */
void check_tag(uint r, uint tag) {
  put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, tag_place(r));
  with_number(1u, tag);
  put_goto(FORM_LABEL, CC_NE, 0u);
}

/* Goes aside unless operand K has TAG, and says whether it may. */
bool check_operand(uint k, uint tag) {
  if (is_known(k)) {
    return false;
  }
  check_tag(ITEM(ITEM_X + k), tag);
  return true;
}

/* ---------- numbers and tests ---------- */

void item_math() {
  uint op = DETAIL_OF(item_at), x = ITEM(ITEM_X), y = ITEM(ITEM_Y);
  bool one = op == OP_NEG || op == OP_SQRT;
  bool checks = check_operand(0u, TAG_NUMBER);
  if (!one && check_operand(1u, TAG_NUMBER)) {
    checks = true;
  }
  if (op == OP_SQRT) {
    load_value(0u, x);
    put_rr(PF2, 0u, 0x151u, 0u, 0u);
  } else if (op == OP_NEG) {
    load_value(0u, x);
    put_place(PLAIN, 0x157u, 0u, CODE_SIGN64);
  } else {
    if (is_ready(item_at, y) && x != y) {
      if (op == OP_ADD || op == OP_MUL) {
        uint other = x;
        x = y;
        y = other;
      } else {
        put_rr(PLAIN, 0u, 0x128u, 1u, 0u);
        y = NO_REGISTER;
      }
    }
    if (y == NO_REGISTER) {
      put_value(PF2, 0u, 0x110u, 0u, x);
    } else {
      load_value(0u, x);
    }
    uint code_of = op == OP_ADD   ? 0x158u
                   : op == OP_MUL ? 0x159u
                   : op == OP_SUB ? 0x15cu
                                  : 0x15eu;
    if (y == NO_REGISTER) {
      put_rr(PF2, 0u, code_of, 0u, 1u);
    } else {
      put_value(PF2, 0u, code_of, 0u, y);
    }
  }
  store_result(TAG_NUMBER);
  if (checks) {
    put_general();
  }
}

/* The branch that directly follows the comparison I and takes its result, perhaps after
 * a check that it is a boolean, or NO_ITEM. Then the flags tell where to go. */
uint branch_after(uint i) {
  uint r = TO_OF(i), j = i + 1u;
  if (labels[j] != 0u || X_OF(j) != r) {
    return NO_ITEM;
  }
  if (KIND_OF(j) == KIND_UNBOX && DETAIL_OF(j) == TAG_BOOLEAN && labels[j + 1u] == 0u &&
      X_OF(j + 1u) == TO_OF(j)) {
    j++;
  }
  /* A branch back calls the runtime first, which changes the flags. */
  return KIND_OF(j) == KIND_WHEN && DETAIL_OF(j) == 0u ? j : NO_ITEM;
}

/* The comparison whose flags item I finds, a branch or the check before it. */
uint order_before(uint i) {
  for (uint j = i - 1u; j + 3u > i; j--) {
    uint kind = KIND_OF(j);
    if (labels[j + 1u] != 0u) {
      return NO_ITEM;
    }
    if (kind == KIND_ORDER || kind == KIND_WORD_ORDER) {
      uint branch = branch_after(j);
      return branch != NO_ITEM && branch >= i ? j : NO_ITEM;
    }
    if (kind != KIND_UNBOX) {
      return NO_ITEM;
    }
  }
  return NO_ITEM;
}

bool compares_floats(uint j) { return KIND_OF(j) == KIND_ORDER; }

/* Equality of floats is in the zero flag, and in the parity flag that there is an order. */
bool is_equality(uint j) { return compares_floats(j) && DETAIL_OF(j) < 2u; }

/* Goes to item TARGET unless register R is true, whatever it is. */
void put_truth(uint r, uint target) {
  put_number(RSI, r, 0u);
  call_helper(HELPER_TRUTH);
  put_rr(PLAIN, 0u, 0x85u, RAX, RAX);
  goto_item(CC_E, target);
}

/* The flags of the comparison become a boolean, and stay as they are. */
void finish_order() {
  if (KIND_OF(item_at) == KIND_WORD_ORDER && ITEM(ITEM_DATA) != 0u) {
    return; /* Only moves separate the comparison and the branch. */
  }
  uint branch = branch_after(item_at);
  if (branch != NO_ITEM && items[branch * ITEM_WORDS + ITEM_Y] != 0u) {
    return;
  }
  uint cc = condition_of(item_at);
  if (is_equality(item_at)) {
    bool same = DETAIL_OF(item_at) == 0u;
    put_rr(PLAIN, 0u, 0x190u | (same ? CC_NP : CC_P), 0u, RAX);
    put_rr(PLAIN, 0u, 0x1b6u, RAX, RAX);
    put_number(RCX, same ? 0u : 1u, 0u);
    put_rr(PLAIN, 0u, 0x140u | CC_NE, RAX, RCX);
  } else {
    put_rr(PLAIN, 0u, 0x190u | cc, 0u, RAX);
    put_rr(PLAIN, 0u, 0x1b6u, RAX, RAX);
  }
  put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  put_rr(PF2, 0u, 0x12au, 0u, RAX);
  store_result(TAG_BOOLEAN);
}

void item_order() {
  uint predicate = DETAIL_OF(item_at), x = ITEM(ITEM_X), y = ITEM(ITEM_Y);
  bool checks = check_operand(0u, TAG_NUMBER);
  if (check_operand(1u, TAG_NUMBER)) {
    checks = true;
  }
  if (predicate == 10u || predicate == 11u) {
    uint other = x;
    x = y;
    y = other;
  }
  load_value(1u, x);
  put_value(P66, 0u, 0x12eu, 1u, y);
  finish_order();
  uint branch = branch_after(item_at);
  if (checks && branch == NO_ITEM) {
    put_general();
  } else if (checks) {
    /* No flags tell the result then, so all up to the branch happens aside. */
    side = 1u;
    put_label(0u);
    require_frame();
    put_helper(item_at);
    if (branch != item_at + 1u) {
      put_helper(item_at + 1u);
    }
    put_truth(X_OF(branch), items[branch * ITEM_WORDS + ITEM_Z]);
    goto_item(CC_ALWAYS, branch + 1u);
    side = 0u;
  }
}

void item_unbox() {
  uint tag = DETAIL_OF(item_at), x = ITEM(ITEM_X);
  uint order = order_before(item_at);
  if (order != NO_ITEM && items[(item_at + 1u) * ITEM_WORDS + ITEM_Y] != 0u) {
    return;
  }
  bool checks = order == NO_ITEM && check_operand(0u, tag);
  load_value(0u, x);
  store_result(tag);
  if (checks) {
    put_general();
  }
}

/* UCOMISD sets ZF for equal and unordered operands. Both signed zeros
 * and NaN are false, exactly as in zx_truth(number). */
void compare_zero(uint x) {
  put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
  put_value(P66, 0u, 0x12eu, 1u, x);
}

/* Use the runtime's integer result directly when neither successor reads
 * the boxed result and no other edge can enter the branch. */
bool branches_on_same(uint i) {
  uint j = i + 1u;
  return KIND_OF(i) == KIND_SAME && KIND_OF(j) == KIND_WHEN && labels[j] == 0u &&
         DETAIL_OF(j) == 0u && TO_OF(i) == X_OF(j) && items[j * ITEM_WORDS + ITEM_Y] != 0u;
}

void item_when() {
  if (ITEM(ITEM_DATA) != 0u) {
    put_jump(condition_of(item_at - ITEM(ITEM_DATA)) ^ 1u);
    return;
  }
  if (branches_on_same(item_at - 1u)) {
    put_rr(PLAIN, 0u, 0x85u, RAX, RAX);
    put_jump(CC_E);
    return;
  }
  uint j = order_before(item_at), x = ITEM(ITEM_X);
  if (j != NO_ITEM) {
    if (!is_equality(j)) {
      put_jump(condition_of(j) ^ 1u);
    } else if (DETAIL_OF(j) == 0u) {
      put_jump(CC_NE);
      put_jump(CC_P);
    } else {
      put_goto(FORM_SKIP, CC_P, 0u);
      put_jump(CC_E);
      put_label(0u);
    }
    return;
  }
  if (is_known(1u)) {
    compare_zero(x);
    put_jump(CC_E);
    return;
  }
  bool checks = check_operand(0u, TAG_BOOLEAN);
  /* The upper half of zero is zero, and that of one is not. */
  put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, value_place(x) + 4u);
  with_number(1u, 0u);
  put_jump(CC_E);
  if (checks) {
    put_label(1u);
    side = 1u;
    put_label(0u);
    require_frame();
    put_truth(x, ITEM(ITEM_Z));
    put_back(1u);
  }
}

void item_opposite() {
  uint tag = DETAIL_OF(item_at);
  if (tag == TAG_NUMBER) {
    compare_zero(ITEM(ITEM_X));
    put_rr(PLAIN, 0u, 0x190u | CC_E, 0u, RAX);
    put_rr(PLAIN, 0u, 0x1b6u, RAX, RAX);
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
    put_rr(PF2, 0u, 0x12au, 0u, RAX);
    store_result(TAG_BOOLEAN);
    return;
  }
  bool checks = tag != TAG_BOOLEAN;
  if (checks) {
    check_tag(ITEM(ITEM_X), TAG_BOOLEAN);
  }
  put_place(PF2, 0x110u, 0u, CODE_ONE);
  put_value(PF2, 0u, 0x15cu, 0u, ITEM(ITEM_X));
  store_result(TAG_BOOLEAN);
  if (checks) {
    put_general();
  }
}

void item_choose() {
  bool checks = check_operand(0u, TAG_BOOLEAN);
  put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, value_place(ITEM(ITEM_X)) + 4u);
  with_number(1u, 0u);
  put_rm(PLAIN, 1u, 0x8du, RAX, RBP, NO_INDEX, tag_place(ITEM(ITEM_Y)));
  put_rm(PLAIN, 1u, 0x8du, RDX, RBP, NO_INDEX, tag_place(ITEM(ITEM_Z)));
  put_rr(PLAIN, 1u, 0x140u | CC_E, RAX, RDX);
  copy_from(RAX, 0u);
  if (checks) {
    put_general();
  }
}

/* ---------- integers ---------- */

/* store_word leaves the unsigned i32 in rax. Only follow the fallthrough
 * edge of a comparison that uses flags alone. No helper or incoming jump
 * may intervene. Copies and constants use rcx and xmm0, never rax. */
bool word_ready(uint r) {
  uint j = item_at;
  for (uint n = 0u; n < 6u; n++) {
    if (labels[j] != 0u) {
      return false;
    }
    j--;
    uint kind = KIND_OF(j);
    if (kind == KIND_WHEN && labels[j] == 0u && DETAIL_OF(j) == 0u &&
        items[j * ITEM_WORDS + ITEM_Y] != 0u && KIND_OF(j - 1u) == KIND_ORDER &&
        TO_OF(j - 1u) == X_OF(j) &&
        ((items[(j - 1u) * ITEM_WORDS] >> ITEM_OPERANDS_SHIFT) & 3u) == 3u) {
      j--;
      continue;
    }
    if (kind == KIND_COPY && TO_OF(j) == r) {
      r = X_OF(j);
      continue;
    }
    if (TO_OF(j) == r) {
      if (kind == KIND_CHANGE) {
        return RESULT_OF(j) == TYPE_I32 && (DETAIL_OF(j) == 5u || DETAIL_OF(j) == 6u);
      }
      return kind == KIND_WORD && TYPE_OF(j) == TYPE_I32 &&
             (DETAIL_OF(j) < OP_SDIV || DETAIL_OF(j) > OP_UREM);
    }
    if (kind != KIND_COPY && kind != KIND_VALUE && kind != KIND_STRING) {
      return false;
    }
  }
  return false;
}

/* Loads operand K, an i32 kept as a double or an i64, or the constant it is. */
void load_word(uint reg, uint k, uint type) {
  uint operand = ITEM(ITEM_X + k);
  if (is_known(k)) {
    put_number(reg, operand, 0u);
  } else if (type == TYPE_I32 && word_ready(operand)) {
    put_copy(0u, reg, RAX);
  } else if (type == TYPE_I64) {
    if (is_ready(item_at, operand)) {
      put_rr(P66, 1u, 0x17eu, 0u, reg);
    } else {
      put_value(PLAIN, 1u, 0x8bu, reg, operand);
    }
  } else if (is_ready(item_at, operand)) {
    put_rr(PF2, 1u, 0x12cu, reg, 0u);
  } else {
    put_value(PF2, 1u, 0x12cu, reg, operand);
  }
}

/* The result is the integer in rax, whose upper half is clear if it is an i32. */
void store_word(uint type) {
  if (type == TYPE_I64) {
    put_rr(P66, 1u, 0x16eu, 0u, RAX);
  } else {
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
    put_rr(PF2, 1u, 0x12au, 0u, RAX);
  }
  store_result(type == TYPE_I64 ? TAG_WORD : TAG_NUMBER);
}

void item_word() {
  uint op = DETAIL_OF(item_at), type = TYPE_OF(item_at);
  uint wide = type == TYPE_I64 ? 1u : 0u;
  bool divides = op >= OP_SDIV && op <= OP_UREM;
  if (op != OP_NEG) {
    load_word(RCX, 1u, type);
  }
  load_word(RAX, 0u, type);
  if (op == OP_NEG) {
    put_rr(PLAIN, wide, 0xf7u, 3u, RAX);
  } else if (op == OP_SHL || op == OP_LSHR || op == OP_ASHR) {
    put_rr(PLAIN, wide, 0xd3u, op == OP_SHL ? 4u : op == OP_LSHR ? 5u : 7u, RAX);
  } else if (divides) {
    bool is_signed = op == OP_SDIV || op == OP_SREM;
    /* The runtime reports zero, and divides by -1. */
    put_rr(PLAIN, wide, 0x85u, RCX, RCX);
    put_goto(FORM_LABEL, CC_E, 0u);
    if (is_signed) {
      put_with(wide, 7u, RCX, 0xffffffffu);
      put_goto(FORM_LABEL, CC_E, 0u);
      put_alone(wide, 0x99u, 0u);
    } else {
      put_rr(PLAIN, 0u, 0x33u, RDX, RDX);
    }
    put_rr(PLAIN, wide, 0xf7u, is_signed ? 7u : 6u, RCX);
    if (op == OP_SREM || op == OP_UREM) {
      put_copy(wide, RAX, RDX);
    }
  } else {
    put_rr(PLAIN, wide,
           op == OP_ADD    ? 0x03u
           : op == OP_SUB  ? 0x2bu
           : op == OP_MUL  ? 0x1afu
           : op == OP_BAND ? 0x23u
           : op == OP_BOR  ? 0x0bu
                           : 0x33u,
           RAX, RCX);
  }
  store_word(type);
  if (divides) {
    put_general();
  }
}

void item_word_order() {
  if (ITEM(ITEM_Z) != 0u) {
    /* Compare the original tag against the right-hand i32 constant. */
    put_rm(PLAIN, 0u, 0x81u, 7u, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
    with_number(4u, ITEM(ITEM_Y));
    finish_order();
    return;
  }
  uint type = TYPE_OF(item_at);
  load_word(RCX, 1u, type);
  load_word(RAX, 0u, type);
  put_rr(PLAIN, type == TYPE_I64 ? 1u : 0u, 0x3bu, RAX, RCX);
  finish_order();
}

/* Checked conversions report errors through the original instruction. */
void item_change() {
  uint convert_mode = DETAIL_OF(item_at), from = TYPE_OF(item_at);
  uint to = RESULT_OF(item_at), x = ITEM(ITEM_X);
  if (convert_mode == 5u || convert_mode == 6u) {
    load_value(0u, x);
    put_rr(PF2, 1u, 0x12cu, RAX, 0u);
    if (!is_known(0u)) {
      check_low_word(convert_mode == 5u);
      put_goto(FORM_LABEL, CC_NE, 0u);
    }
    put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
    store_word(TYPE_I32);
    if (!is_known(0u)) {
      put_general();
    }
    return;
  }
  if (to == TYPE_F64 && (from == TYPE_F32 || (from == TYPE_I32 && convert_mode == 4u))) {
    load_value(0u, x); /* The value holds the same double. */
  } else if (to == TYPE_F32) {
    load_value(0u, x);
    put_rr(PF2, 0u, 0x15au, 0u, 0u);
    put_rr(PF3, 0u, 0x15au, 0u, 0u);
  } else {
    load_word(RAX, 0u, from);
    if (to == TYPE_F64) {
      put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
      put_rr(PF2, from == TYPE_I64 ? 1u : 0u, 0x12au, 0u, RAX);
    } else {
      put_rr(PLAIN, convert_mode == 1u ? 1u : 0u, convert_mode == 1u ? 0x63u : 0x8bu, RAX,
             RAX);
      store_word(to);
      return;
    }
  }
  store_result(TAG_NUMBER);
}

/* ---------- linear memory ---------- */

void item_read() {
  uint kind = DETAIL_OF(item_at);
  load_word(RAX, 0u, TYPE_I32);
  put_rm(PLAIN, 1u, 0x8bu, RCX, R15, NO_INDEX, 0u);
  if (kind == 6u || kind == 7u) {
    put_rm(kind == 6u ? PF3 : PF2, 0u, kind == 6u ? 0x15au : 0x110u, 0u, RCX, RAX, 0u);
    store_result(TAG_NUMBER);
    return;
  }
  put_rm(PLAIN, kind == 5u ? 1u : 0u,
         kind == 0u   ? 0x1b6u
         : kind == 1u ? 0x1beu
         : kind == 2u ? 0x1b7u
         : kind == 3u ? 0x1bfu
                      : 0x8bu,
         RAX, RCX, RAX, 0u);
  store_word(kind == 5u ? TYPE_I64 : TYPE_I32);
}

void item_write() {
  uint kind = DETAIL_OF(item_at), y = ITEM(ITEM_Y);
  bool floats = kind == 4u || kind == 5u;
  if (floats) {
    load_value(1u, y);
    if (kind == 4u) {
      put_rr(PF2, 0u, 0x15au, 1u, 1u);
    }
  } else {
    load_word(RDX, 1u, kind == 3u ? TYPE_I64 : TYPE_I32);
  }
  load_word(RAX, 0u, TYPE_I32);
  put_rm(PLAIN, 1u, 0x8bu, RCX, R15, NO_INDEX, 0u);
  if (floats) {
    put_rm(kind == 4u ? PF3 : PF2, 0u, 0x111u, 1u, RCX, RAX, 0u);
  } else {
    /* A pointer takes eight bytes. Its upper half is clear, as in the register. */
    put_rm(kind == 1u ? P66 : PLAIN, kind == 3u || kind == 6u ? 1u : 0u,
           kind == 0u ? 0x88u : 0x89u, RDX, RCX, RAX, 0u);
  }
}

/* ---------- values ---------- */

void item_value() {
  uint to = ITEM(ITEM_TO), low = ITEM(ITEM_X), high = ITEM(ITEM_Y);
  store_tag(to, DETAIL_OF(item_at));
  if (high == 0u && low < 0x80000000u) {
    put_value(PLAIN, 1u, 0xc7u, 0u, to);
    with_number(4u, low);
  } else {
    put_number(RCX, low, high);
    put_value(PLAIN, 1u, 0x89u, RCX, to);
  }
}

void item_string() {
  uint to = ITEM(ITEM_TO), offset = 16u * ITEM(ITEM_X);
  put_rm(PLAIN, 1u, 0x8bu, RCX, R14, NO_INDEX, offset + 8u);
  store_tag(to, TAG_STRING);
  put_value(PLAIN, 1u, 0x89u, RCX, to);
}

void item_empty() {
  uint first = ITEM(ITEM_X), count = ITEM(ITEM_Y);
  put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
  for (uint k = 0u; k < count; k++) {
    put_rm(PLAIN, 0u, 0x111u, 1u, RBP, NO_INDEX, tag_place(first + k));
  }
}

/* Only a matching value tag makes the payload a heap pointer. */
void item_heap_test() {
  uint x = ITEM(ITEM_X);
  put_rr(PLAIN, 0u, 0x33u, RAX, RAX);
  put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, tag_place(x));
  with_number(1u, DETAIL_OF(item_at));
  put_goto(FORM_SKIP, CC_NE, 0u);
  put_value(PLAIN, 1u, 0x8bu, RCX, x);
  put_rm(P66, 0u, 0x83u, 7u, RCX, NO_INDEX, HEAP_BUILTIN);
  with_number(1u, ITEM(ITEM_Y));
  put_rr(PLAIN, 0u, 0x190u | CC_E, 0u, RAX);
  put_label(0u);
  put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  put_rr(PF2, 0u, 0x12au, 0u, RAX);
  store_result(TAG_NUMBER);
}

/* UNIT_AT truncates toward zero. An unsigned bounds check rejects negative
 * integers and the conversion sentinel for NaN, infinity and overflow. */
void item_unit() {
  check_operand(0u, TAG_STRING);
  check_operand(1u, TAG_NUMBER);
  put_value(PLAIN, 1u, 0x8bu, RAX, ITEM(ITEM_X));
  load_value(0u, ITEM(ITEM_Y));
  put_rr(PF2, 1u, 0x12cu, RCX, 0u);
  put_rm(PLAIN, 1u, 0x3bu, RCX, RAX, NO_INDEX, HEAP_LENGTH);
  put_goto(FORM_LABEL, CC_AE, 0u);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX, HEAP_DATA);
  put_rr(PLAIN, 1u, 0x03u, RCX, RCX);
  put_rm(PLAIN, 0u, 0x1b7u, RAX, RAX, RCX, 0u);
  put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  put_rr(PF2, 0u, 0x12au, 0u, RAX);
  store_result(TAG_NUMBER);
  put_general();
}

/* Dense arrays and strings store their length in the same place. Keep
 * sparse arrays, views and other receivers on the original operation. */
void item_length() {
  uint x = ITEM(ITEM_X);
  put_value(PLAIN, 1u, 0x8bu, RAX, x);
  if (!is_known(0u)) {
    put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, tag_place(x));
    with_number(1u, TAG_STRING);
    put_goto(FORM_SKIP, CC_E, 2u);
    check_tag(x, TAG_ARRAY);
  }
  put_rm(P66, 0u, 0x83u, 7u, RAX, NO_INDEX, HEAP_BUILTIN);
  with_number(1u, 0u);
  put_goto(FORM_LABEL, CC_NE, 0u);
  put_rm(PLAIN, 1u, 0x83u, 7u, RAX, NO_INDEX, HEAP_DATA);
  with_number(1u, 0u);
  put_goto(FORM_LABEL, CC_NE, 0u);
  put_label(2u);
  put_rm(PLAIN, 1u, 0x8bu, RCX, RAX, NO_INDEX, HEAP_LENGTH);
  put_rr(PLAIN, 1u, 0x85u, RCX, RCX);
  put_goto(FORM_LABEL, CC_S, 0u);
  put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
  put_rr(PF2, 1u, 0x12au, 0u, RCX);
  store_result(TAG_NUMBER);
  put_general();
}

/* Mirror zx_plain_slot. The original GET helper handles all other keys,
 * sparse slots, descriptors, prototypes and views. Nothing writes the
 * destination until both inputs and the slot have been checked. */
void item_index() {
  uint x = ITEM(ITEM_X), y = ITEM(ITEM_Y), index = ITEM(ITEM_Z);
  bool constant_index = DETAIL_OF(item_at) == 1u;
  bool in_rax = !constant_index && word_ready(y);
  if (in_rax) {
    put_copy(0u, RCX, RAX);
  }
  check_operand(0u, TAG_ARRAY);
  put_value(PLAIN, 1u, 0x8bu, RAX, x);
  put_rm(P66, 0u, 0x83u, 7u, RAX, NO_INDEX, HEAP_BUILTIN);
  with_number(1u, 0u);
  put_goto(FORM_LABEL, CC_NE, 0u);
  put_rm(PLAIN, 1u, 0x8bu, RDX, RAX, NO_INDEX, HEAP_DATA);
  put_rm(PLAIN, 1u, 0x0bu, RDX, RAX, NO_INDEX, HEAP_PROTOTYPE);
  put_goto(FORM_LABEL, CC_NE, 0u);
  if (constant_index) {
    put_rm(PLAIN, 1u, 0x81u, 7u, RAX, NO_INDEX, HEAP_LENGTH);
    with_number(4u, index);
    put_goto(FORM_LABEL, CC_BE, 0u);
  } else {
    check_operand(1u, TAG_NUMBER);
    /* Unsigned comparison also rejects negatives and the conversion
     * sentinel for infinities, NaN and overflow. Check fractions by round trip. */
    if (!in_rax) {
      load_value(0u, y);
      put_rr(PF2, 1u, 0x12cu, RCX, 0u);
    }
    put_number(RDX, 0xffffffffu, 0u);
    put_rr(PLAIN, 1u, 0x3bu, RCX, RDX);
    put_goto(FORM_LABEL, CC_AE, 0u);
    put_rm(PLAIN, 1u, 0x3bu, RCX, RAX, NO_INDEX, HEAP_LENGTH);
    put_goto(FORM_LABEL, CC_AE, 0u);
    /* Integer results still need both bounds checks. */
    if (!in_rax && DETAIL_OF(item_at) != 2u) {
      put_rr(PLAIN, 0u, 0x157u, 1u, 1u);
      put_rr(PF2, 1u, 0x12au, 1u, RCX);
      put_rr(P66, 0u, 0x12eu, 1u, 0u);
      put_goto(FORM_LABEL, CC_NE, 0u);
    }
    put_rr(PLAIN, 1u, 0xc1u, 4u, RCX);
    with_number(1u, 4u);
  }
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX, HEAP_ITEMS);
  if (!constant_index) {
    put_rr(PLAIN, 1u, 0x03u, RAX, RCX);
  }
  put_rm(PLAIN, 0u, 0x83u, 7u, RAX, NO_INDEX, index * 16u);
  with_number(1u, TAG_VOID);
  put_goto(FORM_LABEL, CC_E, 0u);
  copy_from(RAX, index * 16u);
  put_general();
}

/* Leaves the slots of module Y in rax. */
void put_slots() {
  put_rm(PLAIN, 1u, 0x8bu, RAX, RBX, NO_INDEX, CONTEXT_MODULES);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX,
         MODULE_BYTES * ITEM(ITEM_Y) + MODULE_GLOBALS);
}

/* Leaves the value of capture Y in rax. Only a damaged closure has no cell there. */
void put_capture() {
  uint offset = 16u * ITEM(ITEM_Y);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RBX, NO_INDEX, CONTEXT_CLOSURE);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX, HEAP_ITEMS);
  put_rm(PLAIN, 0u, 0x83u, 7u, RAX, NO_INDEX, offset);
  with_number(1u, TAG_CELL);
  put_goto(FORM_LABEL, CC_NE, 0u);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX, offset + 8u);
  put_rm(PLAIN, 1u, 0x8bu, RAX, RAX, NO_INDEX, HEAP_ITEMS);
}

/* ---------- calls and control flow ---------- */

uint private_slots() {
  return items[FUNCTION_FIELD(item_of, FUNCTION_HEAD) * ITEM_WORDS + ITEM_Y];
}

/* The return address and an even number of pushes need one alignment slot
 * before the next SysV call. The two unconditional pushes cancel out. */
uint dynamic_room(uint saved) {
  return 16u * (FUNCTION_FIELD(item_of, FUNCTION_OUT) + private_slots()) +
         ((COUNT_BITS(saved) & 1u) == 0u ? 8u : 0u);
}

/* The entry: u32 f(context, registers, arguments, locals, count). */
void item_start() {
  put_alone(0u, 0x50u, RBX);
  put_alone(0u, 0x50u, RBP);
  uint saved = ITEM(ITEM_X), room = dynamic_room(saved);
  for (uint reg = R12; reg <= R15; reg++) {
    if ((saved & (1u << (reg - R12))) != 0u) {
      put_alone(0u, 0x50u, reg);
    }
  }
  if (room != 0u) {
    put_with(1u, 5u, RSP, room);
  }
  if (private_slots() != 0u) {
    /* ITEM_DATA marks slots that can be read before their first write. */
    put_copy(1u, RBX, RSI);
    put_stack(PLAIN, 1u, 0x8du, RBP, 128u);
    uint clear_mask = ITEM(ITEM_DATA);
    if (clear_mask != 0u) {
      put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
      for (uint i = 0u; i < private_slots(); i++) {
        if ((clear_mask & (1u << i)) != 0u) {
          put_stack(PLAIN, 0u, 0x111u, 0u, i * 16u);
        }
      }
    }
  } else {
    put_copy(1u, RBX, RDI);
    put_rm(PLAIN, 1u, 0x8du, RBP, RSI, NO_INDEX, 128u);
  }
  if ((saved & SAVE_LOCALS) != 0u) {
    put_copy(1u, R12, RCX);
  }
  if ((saved & SAVE_ARGUMENTS) != 0u) {
    put_copy(1u, R13, RDX);
  }
  if ((saved & SAVE_STRINGS) != 0u) {
    put_rm(PLAIN, 1u, 0x8bu, R14, RBX, NO_INDEX, CONTEXT_STRINGS);
  }
  if ((saved & SAVE_MEMORY) != 0u) {
    call_runtime(CALL_TYPED_MEMORY); /* rdi still is the context. */
    put_copy(1u, R15, RAX);
  }
}

/* The number of the register with the result is the value returned. */
void item_answer() {
  if (KIND_OF(item_at) == KIND_RETRY) {
    put_number(RAX, NO_REGISTER, 0u);
  } else if (private_slots() != 0u) {
    /* Read tag and payload separately to match the preceding stores. */
    copy_to(RBX, 0u);
    put_number(RAX, 0u, 0u);
  } else {
    put_number(RAX, ITEM(ITEM_X), 0u);
  }
  uint saved = X_OF(FUNCTION_FIELD(item_of, FUNCTION_HEAD)), room = dynamic_room(saved);
  if (room != 0u) {
    put_with(1u, 0u, RSP, room);
  }
  for (uint reg = R15; reg >= R12; reg--) {
    if ((saved & (1u << (reg - R12))) != 0u) {
      put_alone(0u, 0x58u, reg);
    }
  }
  put_alone(0u, 0x58u, RBP);
  put_alone(0u, 0x58u, RBX);
  put_alone(0u, 0xc3u, 0u);
}

/* Calls the value of register X, or function Z. The Y arguments are on the stack. */
void item_call_dynamic() {
  require_frame();
  put_line(item_at);
  put_rm(PLAIN, 1u, 0x8du, RSI, RBP, NO_INDEX, tag_place(ITEM(ITEM_TO)));
  if (KIND_OF(item_at) == KIND_CALL_ID) {
    put_number(RDX, ITEM(ITEM_Z), 0u);
  } else {
    put_rm(PLAIN, 1u, 0x8du, RDX, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
  }
  if (ITEM(ITEM_DATA) == NO_REGISTER) {
    put_copy(1u, RCX, RSP);
  } else {
    put_rm(PLAIN, 1u, 0x8du, RCX, RBP, NO_INDEX, tag_place(ITEM(ITEM_DATA)));
  }
  put_number(R8, ITEM(ITEM_Y), 0u);
  call_helper(KIND_OF(item_at) == KIND_CALL_ID ? HELPER_CALL_ID : HELPER_CALL);
}

/* A jump back, from operation Y to X, gives the runtime a turn. */
void item_go() {
  if (DETAIL_OF(item_at) != 0u) {
    put_number(RSI, ITEM(ITEM_X), 0u);
    put_number(RDX, ITEM(ITEM_Y), 0u);
    call_helper(HELPER_BACKEDGE);
  }
  put_jump(CC_ALWAYS);
}

/* Lists the instructions of item I, and says whether its kind is one of these. */
bool list_dynamic(uint i) {
  switch (KIND_OF(i)) {
  case KIND_START:
    item_start();
    break;
  case KIND_VALUE:
    item_value();
    break;
  case KIND_STRING:
    item_string();
    break;
  case KIND_COPY:
    copy_to(RBP, tag_place(ITEM(ITEM_TO)));
    break;
  case KIND_GIVEN:
    /* Optional arguments use the incoming count. A missing argument may
     * have no backing array at all. Both paths leave the payload in xmm0. */
    if (DETAIL_OF(i) != 0u) {
      put_with(0u, 7u, R8, ITEM(ITEM_Y));
      put_goto(FORM_LABEL, CC_BE, 0u);
    }
    copy_from(R13, 16u * ITEM(ITEM_Y));
    if (DETAIL_OF(i) != 0u) {
      put_label(1u);
      side = 1u;
      put_label(0u);
      put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
      store_result(TAG_VOID);
      put_back(1u);
    }
    break;
  case KIND_LOCAL_GET:
    copy_from(R12, 16u * ITEM(ITEM_Y));
    break;
  case KIND_LOCAL_SET:
    copy_to(R12, 16u * ITEM(ITEM_Y));
    break;
  case KIND_SLOT_GET:
    put_slots();
    copy_from(RAX, 16u * ITEM(ITEM_Z));
    break;
  case KIND_SLOT_SET:
    put_slots();
    copy_to(RAX, 16u * ITEM(ITEM_Z));
    break;
  case KIND_CAPTURE_GET:
    put_capture();
    copy_from(RAX, 0u);
    put_general();
    break;
  case KIND_CAPTURE_SET:
    put_capture();
    copy_to(RAX, 0u);
    put_general();
    break;
  case KIND_MATH:
    item_math();
    break;
  case KIND_ORDER:
    item_order();
    break;
  case KIND_UNBOX:
    item_unbox();
    break;
  case KIND_OPPOSITE:
    item_opposite();
    break;
  case KIND_CHOOSE:
    item_choose();
    break;
  case KIND_WORD:
    item_word();
    break;
  case KIND_WORD_ORDER:
    item_word_order();
    break;
  case KIND_CHANGE:
    item_change();
    break;
  case KIND_READ:
    item_read();
    break;
  case KIND_WRITE:
    item_write();
    break;
  case KIND_EMPTY:
    item_empty();
    break;
  case KIND_GIVE:
    copy_to(RSP, 16u * ITEM(ITEM_Y));
    break;
  case KIND_CALL_VALUE:
  case KIND_CALL_ID:
    item_call_dynamic();
    break;
  case KIND_RESULT_TYPE:
    put_rm(PLAIN, 1u, 0x8du, RSI, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
    call_helper(HELPER_RESULT_TYPE);
    if (ITEM(ITEM_Z) != 0u) {
      put_rr(PLAIN, 0u, 0x8bu, RAX, RAX);
      store_word(TYPE_I32);
      break;
    }
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
    put_rr(PF2, 0u, 0x12au, 0u, RAX);
    store_result(TAG_NUMBER);
    break;
  case KIND_HEAP_TEST:
    item_heap_test();
    break;
  case KIND_UNIT:
    item_unit();
    break;
  case KIND_LENGTH:
    item_length();
    break;
  case KIND_INDEX:
    item_index();
    break;
  case KIND_SAME:
    if (DETAIL_OF(i) != 0u) {
      if (is_known(1u) && !branches_on_same(i)) {
        /* cmpeqsd produces all ones for ordered equality, zero otherwise.
         * Keep ten ones in the exponent to form 1.0 or 0.0 directly. */
        load_value(0u, ITEM(ITEM_X));
        put_value(PF2, 0u, 0x1c2u, 0u, ITEM(ITEM_Y));
        with_number(1u, 0u);
        put_rr(P66, 0u, 0x173u, 2u, 0u);
        with_number(1u, 54u);
        put_rr(P66, 0u, 0x173u, 6u, 0u);
        with_number(1u, 52u);
        store_result(TAG_NUMBER);
        break;
      }
      /* Different tags and unequal doubles leave eax zero. For unordered
       * doubles ZF and PF are both set, so setnp rejects NaN too. */
      put_rr(PLAIN, 0u, 0x33u, RAX, RAX);
      if (!is_known(1u)) {
        put_rm(PLAIN, 0u, 0x83u, 7u, RBP, NO_INDEX, tag_place(ITEM(ITEM_Y)));
        with_number(1u, DETAIL_OF(i));
        put_goto(FORM_SKIP, CC_NE, 0u);
      }
      load_value(1u, ITEM(ITEM_X));
      put_value(P66, 0u, 0x12eu, 1u, ITEM(ITEM_Y));
      put_goto(FORM_SKIP, CC_NE, 0u);
      put_rr(PLAIN, 0u, 0x190u | CC_NP, 0u, RAX);
      put_label(0u);
    } else {
      /* SysV passes each ZxValue in two integer registers. Read both arguments
       * before storing the result, which can share either argument slot. */
      put_rm(PLAIN, 0u, 0x8bu, RDI, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
      put_value(PLAIN, 1u, 0x8bu, RSI, ITEM(ITEM_X));
      put_rm(PLAIN, 0u, 0x8bu, RDX, RBP, NO_INDEX, tag_place(ITEM(ITEM_Y)));
      put_value(PLAIN, 1u, 0x8bu, RCX, ITEM(ITEM_Y));
      call_runtime(CALL_SAME);
    }
    if (branches_on_same(i)) {
      break;
    }
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
    put_rr(PF2, 0u, 0x12au, 0u, RAX);
    store_result(TAG_NUMBER);
    break;
  case KIND_TAG:
    if (ITEM(ITEM_Z) != 0u) {
      put_rm(PLAIN, 0u, 0x8bu, RAX, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
      store_word(TYPE_I32);
      break;
    }
    put_rr(PLAIN, 0u, 0x157u, 0u, 0u);
    put_rm(PF2, 0u, 0x12au, 0u, RBP, NO_INDEX, tag_place(ITEM(ITEM_X)));
    store_result(TAG_NUMBER);
    break;
  case KIND_HELPER:
    require_frame();
    put_helper(i);
    break;
  case KIND_GO:
    item_go();
    break;
  case KIND_WHEN:
    if (DETAIL_OF(i) != 0u) {
      call_helper(HELPER_POLL);
    }
    item_when();
    break;
  case KIND_RETRY:
  case KIND_ANSWER:
    item_answer();
    break;
  default:
    return false;
  }
  return true;
}
