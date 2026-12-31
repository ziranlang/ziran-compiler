/* x86-64 instructions for machine_rules.glsl. Read as C99 and as GLSL.
 *
 * An item first lists its instructions with the put functions. machine_encode then turns
 * the list into bytes, or only counts them. A GPU's compiler copies a function to every
 * place that calls it, so the long part, the encoding, is called at one place only.
 *
 * Opcodes and encodings: Intel 64 and IA-32 Architectures Software Developer's Manual,
 * volume 2. */

#define RAX 0u
#define RCX 1u
#define RDX 2u
#define RBX 3u
#define RSP 4u
#define RBP 5u
#define RSI 6u
#define RDI 7u
#define R11 11u
#define R12 12u
#define NO_INDEX 4u /* RSP cannot be an index, so its number says there is none. */

#define CC_O 0u
#define CC_B 2u
#define CC_AE 3u
#define CC_E 4u
#define CC_NE 5u
#define CC_BE 6u
#define CC_A 7u
#define CC_S 8u
#define CC_NS 9u
#define CC_P 10u
#define CC_NP 11u
#define CC_L 12u
#define CC_GE 13u
#define CC_LE 14u
#define CC_G 15u
#define CC_ALWAYS 16u

/* The prefix that is a part of many instructions: none, 66, f3 or f2. */
#define PLAIN 0u
#define P66 1u
#define PF3 2u
#define PF2 3u

/* A listed instruction has five words:
 *   opcode | table << 8 | prefix << 10 | wide << 12 | lock << 13 | fs << 14 |
 *     register << 16 | base << 20 | index << 24 | form << 28
 *   the offset, item, label or relocation
 *   the low and high word of its constant
 *   scale | 4 if there is no BASE | bytes of the constant << 4
 * The table is 0 for opcodes of one byte, 1 after 0f, 2 after 0f 38 and 3 after 0f 3a, so
 * 0x1b6 is 0f b6. WIDE means 64 bits. */
#define FORM_ALONE 0u    /* BASE is a part of the opcode */
#define FORM_REGISTER 1u /* the other operand is the register BASE */
#define FORM_MEMORY 2u   /* or the memory at BASE + INDEX * SCALE + the offset */
#define FORM_SYMBOL 3u   /* or the memory at a symbol */
#define FORM_ITEM 4u     /* or the memory at an item */
#define FORM_THREAD 5u   /* or the register BASE and a thread's symbol as a number */
#define FORM_CALL 6u     /* a call of a symbol */
#define FORM_GOTO 7u     /* a jump or call to an item, */
#define FORM_NEAR 8u     /* which is within 127 bytes, */
#define FORM_SKIP 9u     /* or to a label of this item within 127 bytes */
#define FORM_MARK 10u    /* puts a label here */
#define FORM_BYTES 11u   /* only the constant */
#define FORM_ABSOLUTE 12u /* or the memory at the offset alone */
#define FORM_FIXED 13u /* like FORM_MEMORY, but a symbol's address is the offset */
#define FORM_ADDRESS 14u /* only the address of a symbol, eight bytes */

#define LIST_WORDS 5u
#define LIST_SIZE 40u
STATE uint list[LIST_WORDS * LIST_SIZE];
STATE uint list_count;

RULE void put_listed(uint head, uint form, uint second) {
  uint at = LIST_WORDS * list_count;
  list[at] = head | (form << 28);
  list[at + 1u] = second;
  list[at + 2u] = 0u;
  list[at + 3u] = 0u;
  list[at + 4u] = 0u;
  list_count++;
}

RULE void put_rr(uint prefix, uint wide, uint op, uint reg, uint other) {
  put_listed(op | (prefix << 10) | (wide << 12) | (reg << 16) | (other << 20),
             FORM_REGISTER, 0u);
}

RULE void put_rm(uint prefix, uint wide, uint op, uint reg, uint base, uint index, uint scale,
            uint offset) {
  put_listed(op | (prefix << 10) | (wide << 12) | (reg << 16) | (base << 20) |
                 (index << 24),
             FORM_MEMORY, offset);
  list[LIST_WORDS * list_count - 1u] = scale;
}

STATE uint frame_register; /* where the frame of the function is */

/* An operand in the frame. */
RULE void put_stack(uint prefix, uint wide, uint op, uint reg, uint offset) {
  put_rm(prefix, wide, op, reg, frame_register, NO_INDEX, 0u, offset);
}

/* An instruction without operands, or with REG as a part of its opcode. */
RULE void put_alone(uint wide, uint op, uint reg) {
  put_listed(op | (wide << 12) | (reg << 20), FORM_ALONE, 0u);
}

RULE void with_lock() { list[LIST_WORDS * (list_count - 1u)] |= 1u << 13; }

/* Gives the last instruction a constant of 1, 2, 4 or 8 bytes. */
RULE void with_number(uint bytes, uint low, uint high) {
  uint at = LIST_WORDS * (list_count - 1u);
  list[at + 2u] = low;
  list[at + 3u] = high;
  list[at + 4u] |= bytes << 4;
}

RULE uint jump_opcode(uint cc, bool near) {
  return near ? (cc == CC_ALWAYS ? 0xebu : 0x70u | cc)
              : (cc == CC_ALWAYS ? 0xe9u : 0x180u | cc);
}

/* A short jump to one of this item's labels 0 to 3. */
RULE void put_skip(uint cc, uint to) { put_listed(jump_opcode(cc, true), FORM_SKIP, to); }

RULE void put_label(uint made) { put_listed(0u, FORM_MARK, made); }

/* One of the A_ operations, or 7 to compare, with a constant. */
RULE void put_with(uint wide, uint op, uint reg, uint value) {
  bool small = value + 128u < 256u;
  put_rr(PLAIN, wide, small ? 0x83u : 0x81u, op, reg);
  with_number(small ? 1u : 4u, value, 0u);
}

/* Copies 32 or 64 bits. The upper half of a 32-bit value becomes clear. */
RULE void put_copy(uint wide, uint to, uint from) {
  if (to != from) {
    put_rr(PLAIN, wide, 0x8bu, to, from);
  }
}

RULE void put_number(uint reg, uint low, uint high) {
  if (low == 0u && high == 0u) {
    put_rr(PLAIN, 0u, 0x33u, reg, reg);
  } else if (high == 0xffffffffu && low >= 0x80000000u) {
    put_rr(PLAIN, 1u, 0xc7u, 0u, reg);
    with_number(4u, low, 0u);
  } else {
    put_alone(high != 0u ? 1u : 0u, 0xb8u, reg);
    with_number(high != 0u ? 8u : 4u, low, high);
  }
}

/* ---------- bytes ---------- */

STATE uint place;     /* where the next byte goes */
STATE uint unwritten; /* the word there as far as it is known */
STATE uint labels_at[4];
STATE uint gathered[6]; /* the bytes of one instruction, */
STATE uint filled;      /* and how many they are */

/* Adds the low BYTES of VALUE to the instruction. The others are clear. */
RULE void gather(uint value, uint bytes) {
  uint word = filled >> 2, shift = 8u * (filled & 3u);
  gathered[word] |= value << shift;
  if (shift != 0u) {
    gathered[word + 1u] |= value >> (32u - shift);
  }
  filled += bytes;
}

/* Writes the gathered instruction. Items share the words at their ends. */
RULE void write_gathered() {
  uint shift = 8u * (place & 3u), at = place >> 2;
  uint bytes = (place & 3u) + filled, rest = unwritten;
  uint k = 0u;
  while (bytes >= 4u) {
    atomicOr(code[at + k], rest | (gathered[k] << shift));
    rest = shift != 0u ? gathered[k] >> (32u - shift) : 0u;
    bytes -= 4u;
    k++;
  }
  unwritten = rest | (gathered[k] << shift);
}

/* An instruction that names one of these byte registers needs a prefix: spl, bpl, sil and
 * dil have the numbers of ah, ch, dh and bh. */
RULE bool has_byte(uint op, uint reg, uint base, uint form) {
  if (op == 0x88u || op == 0x3au || op == 0x84u) {
    return reg >= 4u;
  }
  return form == FORM_REGISTER && base >= 4u &&
         (op == 0x1b6u || op == 0x1beu || (op & 0x3f0u) == 0x190u);
}

/* Counts the bytes of the list from `place` on, and writes them when WRITE is true. Then
 * it goes through the list twice, because a jump needs its label first. */
RULE void machine_encode(bool write) {
  uint start = place;
  unwritten = 0u;
  for (uint turn = write ? 0u : 1u; turn < 2u; turn++) {
    place = start;
    for (uint n = 0u; n < list_count; n++) {
      uint first = LIST_WORDS * n, head = list[first], second = list[first + 1u];
      uint form = head >> 28;
      if (form == FORM_MARK) {
        labels_at[second] = place;
        continue;
      }
      uint op = head & 0x3ffu, prefix = (head >> 10) & 3u, reg = (head >> 16) & 15u;
      uint base = (head >> 20) & 15u, index = (head >> 24) & 15u;
      uint constant = list[first + 4u] >> 4;
      for (uint k = 0u; k < 6u; k++) {
        gathered[k] = 0u;
      }
      filled = 0u;
      if (form != FORM_BYTES && form != FORM_ADDRESS) {
        if ((head & (1u << 13)) != 0u) {
          gather(0xf0u, 1u);
        }
        if ((head & (1u << 14)) != 0u) {
          gather(0x64u, 1u);
        }
        if (prefix != 0u) {
          gather(prefix == P66 ? 0x66u : prefix == PF3 ? 0xf3u : 0xf2u, 1u);
        }
        uint rex = (((head >> 12) & 1u) << 3) | ((reg >> 3) << 2) | (base >> 3);
        if ((form == FORM_MEMORY || form == FORM_FIXED) && index != NO_INDEX) {
          rex |= (index >> 3) << 1;
        }
        if (rex != 0u || has_byte(op, reg, base, form)) {
          gather(0x40u | rex, 1u);
        }
        if (op > 0xffu) {
          gather(0x0fu, 1u);
          if (op > 0x1ffu) {
            gather(op > 0x2ffu ? 0x3au : 0x38u, 1u);
          }
        }
        gather((op & 255u) | (form == FORM_ALONE ? base & 7u : 0u), 1u);
      }
      uint field = (reg & 7u) << 3;
      if (form == FORM_REGISTER) {
        gather(0xc0u | field | (base & 7u), 1u);
      } else if (form == FORM_MEMORY) {
        uint size = second + 128u < 256u ? 0x40u : 0x80u;
        if (second == 0u && (base & 7u) != RBP) {
          size = 0u;
        }
        if (index != NO_INDEX || (base & 7u) == RSP) {
          gather(size | field | 4u, 1u);
          gather(((list[first + 4u] & 3u) << 6) | ((index & 7u) << 3) | (base & 7u), 1u);
        } else {
          gather(size | field | (base & 7u), 1u);
        }
        if (size == 0x40u) {
          gather(second & 255u, 1u);
        } else if (size == 0x80u) {
          gather(second, 4u);
        }
      } else if (form == FORM_ABSOLUTE) {
        gather(field | 4u, 1u);
        gather(0x25u, 1u);
        gather(second, 4u);
      } else if (form == FORM_SYMBOL || form == FORM_THREAD || form == FORM_CALL ||
                 form == FORM_FIXED || form == FORM_ADDRESS) {
        /* The linker fills in four or eight bytes. */
        if (form == FORM_SYMBOL) {
          gather(field | 5u, 1u);
        } else if (form == FORM_THREAD) {
          gather(0xc0u | field | (base & 7u), 1u);
        } else if (form == FORM_FIXED) {
          uint bare = list[first + 4u] & 4u, low = bare != 0u ? RBP : base & 7u;
          if (bare != 0u || index != NO_INDEX || low == RSP) {
            gather((bare != 0u ? 0u : 0x80u) | field | 4u, 1u);
            gather(((list[first + 4u] & 3u) << 6) | ((index & 7u) << 3) | low, 1u);
          } else {
            gather(0x80u | field | low, 1u);
          }
        }
        if (write && turn == 1u) {
          relocations[RELOCATION_WORDS * second] = place + filled;
          relocations[RELOCATION_WORDS * second + 1u] = constant;
        }
        gather(0u, form == FORM_ADDRESS ? 8u : 4u);
      } else if (form != FORM_ALONE && form != FORM_BYTES) {
        /* The distance from the end of this instruction. */
        uint to = form == FORM_SKIP ? labels_at[second] : sizes[second];
        bool near = form == FORM_NEAR || form == FORM_SKIP;
        if (form == FORM_ITEM) {
          gather(field | 5u, 1u);
        }
        uint ahead = to - (place + filled + (near ? 1u : 4u) + constant);
        gather(near ? ahead & 255u : ahead, near ? 1u : 4u);
      }
      if (constant != 0u) {
        uint low = list[first + 2u];
        gather(constant >= 4u ? low : low & ((1u << (8u * constant)) - 1u),
               constant >= 4u ? 4u : constant);
        if (constant == 8u) {
          gather(list[first + 3u], 4u);
        }
      }
      if (write && turn == 1u) {
        write_gathered();
      }
      place += filled;
    }
  }
  if (unwritten != 0u) {
    atomicOr(code[place >> 2], unwritten);
  }
}
