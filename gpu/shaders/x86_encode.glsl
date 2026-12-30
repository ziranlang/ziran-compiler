/* x86-64 instructions. Read as C99 and as GLSL.
 *
 * An item first lists its instructions with the put functions. x86_encode then turns the
 * list into bytes, or only counts them. A GPU's compiler copies a function to every place
 * that calls it, so the long part, the encoding, is called at one place only. */

#define RAX 0u
#define RCX 1u
#define RDX 2u
#define RBX 3u
#define RSP 4u
#define RBP 5u
#define RSI 6u
#define RDI 7u
#define R8 8u
#define R9 9u
#define R10 10u
#define R11 11u
#define R12 12u
#define R13 13u
#define R14 14u
#define R15 15u
#define NO_INDEX 4u /* RSP cannot be an index, so its number says there is none. */

#define CC_O 0u
#define CC_B 2u
#define CC_AE 3u
#define CC_E 4u
#define CC_NE 5u
#define CC_BE 6u
#define CC_A 7u
#define CC_S 8u
#define CC_P 10u
#define CC_NP 11u
#define CC_L 12u
#define CC_GE 13u
#define CC_LE 14u
#define CC_G 15u
#define CC_ALWAYS 16u

/* The prefix that is a part of many SSE instructions: none, 66, f3 or f2. */
#define PLAIN 0u
#define P66 1u
#define PF3 2u
#define PF2 3u

/* A listed instruction has four words:
 *   opcode | prefix << 9 | wide << 11 | register << 12 | base << 16 | index << 20 |
 *     form << 24 | bytes of the constant << 28 | side << 31
 * An opcode above 255 is one of the second table, and WIDE means 64 bits. Next come the
 * offset, place or label, and the low and high word of the constant. */
#define FORM_ALONE 0u    /* BASE is a part of the opcode */
#define FORM_REGISTER 1u /* the other operand is the register BASE */
#define FORM_MEMORY 2u   /* or the memory at BASE + INDEX + the offset */
#define FORM_PLACE 3u    /* or the memory at a place in the code section */
#define FORM_GOTO 4u     /* a jump or call to a place, */
#define FORM_NEAR 5u     /* which is within 127 bytes, */
#define FORM_LABEL 6u    /* or to a label of this item, */
#define FORM_SKIP 7u     /* which is within 127 bytes */
#define FORM_MARK 8u     /* puts a label here */
#define FORM_KEEP 9u     /* stores or loads several registers */

#define LIST_SIZE 56u
uint list[4u * LIST_SIZE];
uint list_count;
/* Code of the usual way is side 0. What runs rarely is side 1, behind all of it. */
uint side;

void put_listed(uint head, uint form, uint second, uint third) {
  uint at = 4u * list_count;
  list[at] = head | (form << 24) | (side << 31);
  list[at + 1u] = second;
  list[at + 2u] = third;
  list[at + 3u] = 0u;
  list_count++;
}

void put_rr(uint prefix, uint wide, uint op, uint reg, uint other) {
  put_listed(op | (prefix << 9) | (wide << 11) | (reg << 12) | (other << 16),
             FORM_REGISTER, 0u, 0u);
}

void put_rm(uint prefix, uint wide, uint op, uint reg, uint base, uint index,
            uint offset) {
  put_listed(op | (prefix << 9) | (wide << 11) | (reg << 12) | (base << 16) |
                 (index << 20),
             FORM_MEMORY, offset, 0u);
}

/* An operand in the frame. */
void put_stack(uint prefix, uint wide, uint op, uint reg, uint offset) {
  put_rm(prefix, wide, op, reg, RSP, NO_INDEX, offset);
}

/* An operand in the code section. */
void put_place(uint prefix, uint op, uint reg, uint target) {
  put_listed(op | (prefix << 9) | (reg << 12), FORM_PLACE, target, 0u);
}

/* An instruction without operands, or with REG as a part of its opcode. */
void put_alone(uint wide, uint op, uint reg) {
  put_listed(op | (wide << 11) | (reg << 16), FORM_ALONE, 0u, 0u);
}

/* Gives the last instruction a constant of 1, 2 or 4 bytes. */
void with_number(uint bytes, uint value) {
  uint at = 4u * (list_count - 1u);
  list[at] |= bytes << 28;
  list[at + 2u] = value;
}

uint jump_opcode(uint cc, uint form) {
  return form == FORM_NEAR || form == FORM_SKIP ? (cc == CC_ALWAYS ? 0xebu : 0x70u | cc)
                                                : (cc == CC_ALWAYS ? 0xe9u : 0x180u | cc);
}

/* FORM_LABEL or FORM_SKIP to one of this item's labels 0 to 3. */
void put_goto(uint form, uint cc, uint to) {
  put_listed(jump_opcode(cc, form), form, to, 0u);
}

void put_label(uint made) { put_listed(0u, FORM_MARK, made, 0u); }

void put_call(uint target) { put_listed(0xe8u, FORM_GOTO, target, 0u); }

/* Stores or loads the registers in the lower half of MASK and the xmm registers in the
 * upper half, at OFFSET in the frame and up. */
void put_keep(uint store, uint mask, uint offset) {
  if (mask != 0u) {
    put_listed(store, FORM_KEEP, mask, offset);
  }
}

/* One of add 0, or 1, and 4, sub 5, xor 6 and cmp 7 with a constant. */
void put_with(uint wide, uint op, uint reg, uint value) {
  bool small = value + 128u < 256u;
  put_rr(PLAIN, wide, small ? 0x83u : 0x81u, op, reg);
  with_number(small ? 1u : 4u, value);
}

/* Copies 32 or 64 bits. The upper half of a 32-bit value is always clear. */
void put_copy(uint wide, uint to, uint from) {
  if (to != from) {
    put_rr(PLAIN, wide, 0x8bu, to, from);
  }
}

/* A constant that leaves the flags alone. */
void put_number(uint reg, uint low, uint high) {
  if (high == 0xffffffffu && low >= 0x80000000u) {
    put_rr(PLAIN, 1u, 0xc7u, 0u, reg);
    with_number(4u, low);
  } else {
    put_alone(high != 0u ? 1u : 0u, 0xb8u, reg);
    with_number(high != 0u ? 7u : 4u, low);
    list[4u * list_count - 1u] = high;
  }
}

/* ---------- bytes ---------- */

uint place[2];    /* where the next byte of each side goes */
uint unwritten[2]; /* the word there as far as it is known */
uint labels_at[4];
uint gathered[5]; /* the bytes of one instruction, */
uint filled;      /* and how many they are */

/* Adds the low BYTES of VALUE to the instruction. The others are clear. */
void gather(uint value, uint bytes) {
  uint word = filled >> 2, shift = 8u * (filled & 3u);
  gathered[word] |= value << shift;
  if (shift != 0u) {
    gathered[word + 1u] |= value >> (32u - shift);
  }
  filled += bytes;
}

/* Writes the gathered instruction to side S. Items share the words at their ends. */
void write_gathered(uint s) {
  uint shift = 8u * (place[s] & 3u), at = (place[s] - code_base) >> 2;
  uint bytes = (place[s] & 3u) + filled, rest = unwritten[s];
  uint k = 0u;
  while (bytes >= 4u) {
    atomicOr(code[at + k], rest | (gathered[k] << shift));
    rest = shift != 0u ? gathered[k] >> (32u - shift) : 0u;
    bytes -= 4u;
    k++;
  }
  unwritten[s] = rest | (gathered[k] << shift);
}

/* Counts the bytes of the list from place[0] and place[1] on, and writes them when WRITE
 * is true. Then it goes through the list twice, because a jump needs its label first. */
void x86_encode(bool write) {
  uint start = place[0], start_aside = place[1];
  unwritten[0] = 0u;
  unwritten[1] = 0u;
  for (uint turn = write ? 0u : 1u; turn < 2u; turn++) {
    uint n = 0u, kept = 0u, kept_offset = 0u;
    place[0] = start;
    place[1] = start_aside;
    while (n < list_count) {
      uint head = list[4u * n], second = list[4u * n + 1u];
      uint low = list[4u * n + 2u], high = list[4u * n + 3u];
      uint form = (head >> 24) & 15u, s = head >> 31;
      if (form == FORM_MARK) {
        labels_at[second] = place[s];
        n++;
        continue;
      }
      if (form == FORM_KEEP) {
        if (kept == 0u) {
          kept = second;
          kept_offset = low;
        }
        uint bit = COUNT_BITS((kept & (0u - kept)) - 1u);
        bool store = (head & 1u) != 0u;
        head = bit < 16u ? (store ? 0x89u : 0x8bu) | (1u << 11) | (bit << 12)
                         : (store ? 0x111u : 0x110u) | (PF2 << 9) | ((bit - 16u) << 12);
        head |= (RSP << 16) | (NO_INDEX << 20);
        form = FORM_MEMORY;
        second = kept_offset;
        kept &= kept - 1u;
        kept_offset += 8u;
        if (kept == 0u) {
          n++;
        }
      } else {
        n++;
      }
      uint op = head & 511u, prefix = (head >> 9) & 3u, reg = (head >> 12) & 15u;
      uint base = (head >> 16) & 15u, index = (head >> 20) & 15u;
      uint constant = (head >> 28) & 7u;
      for (uint k = 0u; k < 5u; k++) {
        gathered[k] = 0u;
      }
      filled = 0u;
      if (prefix != 0u) {
        gather(prefix == P66 ? 0x66u : prefix == PF3 ? 0xf3u : 0xf2u, 1u);
      }
      uint rex = (((head >> 11) & 1u) << 3) | ((reg >> 3) << 2) | (base >> 3);
      if (form == FORM_MEMORY && index != NO_INDEX) {
        rex |= (index >> 3) << 1;
      }
      /* Storing a byte of rsi, rdi or rbp needs the prefix too. */
      if (rex != 0u || op == 0x88u) {
        gather(0x40u | rex, 1u);
      }
      if (op > 255u) {
        gather(0x0fu, 1u);
      }
      gather((op & 255u) | (form == FORM_ALONE ? base & 7u : 0u), 1u);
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
          gather(((index & 7u) << 3) | (base & 7u), 1u);
        } else {
          gather(size | field | (base & 7u), 1u);
        }
        if (size == 0x40u) {
          gather(second & 255u, 1u);
        } else if (size == 0x80u) {
          gather(second, 4u);
        }
      } else if (form != FORM_ALONE) {
        /* The distance from the end of this instruction. */
        uint to = form == FORM_LABEL || form == FORM_SKIP ? labels_at[second] : second;
        bool near = form == FORM_NEAR || form == FORM_SKIP;
        if (form == FORM_PLACE) {
          gather(field | 5u, 1u);
        }
        uint ahead = to - (place[s] + filled + (near ? 1u : 4u) + constant);
        gather(near ? ahead & 255u : ahead, near ? 1u : 4u);
      }
      if (constant == 7u) {
        gather(low, 4u);
        gather(high, 4u);
      } else if (constant != 0u) {
        gather(constant == 4u ? low : low & ((1u << (8u * constant)) - 1u), constant);
      }
      if (write && turn == 1u) {
        write_gathered(s);
      }
      place[s] += filled;
    }
  }
  for (uint s = 0u; s < 2u; s++) {
    if (unwritten[s] != 0u) {
      atomicOr(code[(place[s] - code_base) >> 2], unwritten[s]);
    }
  }
}
