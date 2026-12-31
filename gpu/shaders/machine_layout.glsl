/* What the planner in machine/ and the rules that write machine code for C agree on.
 * This file is read as C99 and as GLSL, so it holds nothing but numbers. */
#ifndef ZIRAN_MACHINE_LAYOUT
#define ZIRAN_MACHINE_LAYOUT

/* An item becomes one or a few instructions. All its operands have their place: a
 * processor register, the frame, memory or a number. Its words: */
#define MI_WORDS 8u
#define MI_KIND 0u /* the kind, and what follows below */
#define MI_TO 1u   /* where the result goes. Jumps: the item they go to. */
#define MI_X 2u
#define MI_Y 3u
#define MI_BASE 4u  /* memory: a place with an address, or AT_SYMBOL */
#define MI_INDEX 5u /* and a second one to add, or AT_NONE. The relocation of a symbol. */
#define MI_OFFSET 6u
#define MI_VALUE 7u /* the operand that is AT_NUMBER, extended with its sign */

#define MI_TYPE_SHIFT 8u    /* of the operands, MT_ in machine/unit.h */
#define MI_RESULT_SHIFT 11u /* of the result */
#define MI_DETAIL_SHIFT 14u /* which operation, comparison or kind of access: 6 bits */
#define MI_SCALE_SHIFT 20u  /* the index counts 1, 2, 4 or 8 bytes */
#define MI_FLAG_SHIFT 24u

/* Places. A number below 16 is a processor register: general or xmm, by the type. */
#define AT_NONE 0xffffffffu
#define AT_FRAME 0x80000000u  /* plus the offset from rsp in bytes */
#define AT_NUMBER 0x40000000u /* MI_VALUE */
#define AT_SYMBOL 0x20000000u /* MI_BASE only: relative to rip, with a relocation */
#define AT_MEMORY 0x10000000u /* MI_Y only: at the address that MI_BASE and so on give */

#define T_I32 1u
#define T_I64 2u
#define T_F32 3u
#define T_F64 4u
#define T_V128 5u

/* Kinds of items */
#define K_NOTHING 0u
#define K_HEAD 1u    /* X the registers to save, a bit each, VALUE the bytes of the frame */
#define K_RETURN 2u  /* the same words */
#define K_MOVE 3u    /* TO = X */
#define K_NUMBER 4u  /* TO = the bits X (low) and Y (high) */
#define K_ADDRESS 5u /* TO = the address of the memory */
#define K_LOAD 6u    /* DETAIL is ML_ */
#define K_STORE 7u   /* DETAIL is MS_, X the value */
#define K_ALU 8u     /* TO = X DETAIL Y. DETAIL is A_ */
#define K_ALU_STORE 9u /* the memory = itself DETAIL X */
#define K_SHIFT 10u    /* DETAIL is 4 left, 5 right, 7 right with the sign, 0 rotate */
#define K_DIVIDE 11u   /* DETAIL: bit 0 the remainder, bit 1 unsigned */
#define K_NEGATE 12u
#define K_INVERT 13u
#define K_COMPARE 14u /* TO = 0 or 1. DETAIL is MC_. FLAG_TEST: of X & Y with 0. */
#define K_BRANCH 15u  /* the same, but goes to item TO */
#define K_SELECT 16u  /* the same, but TO is BASE or INDEX, of the type of the result */
#define K_FLOAT 17u   /* DETAIL is the operation's second opcode byte - 0x50 */
#define K_CONVERT 18u /* DETAIL is MV_ */
#define K_BITS 19u    /* DETAIL is B_ */
#define K_OVERFLOW 20u /* DETAIL is MF_. BASE gets the flag. */
#define K_ATOMIC 21u   /* DETAIL is MA_ | the logarithm of the size << 4 */
#define K_FENCE 22u
#define K_PAUSE 23u
#define K_TRAP 24u
#define K_JUMP 25u       /* to item TO */
#define K_CALL 26u       /* item TO, */
#define K_CALL_SYMBOL 27u /* or a symbol by the relocation INDEX, */
#define K_CALL_VALUE 28u  /* or the address X */
#define K_TABLE 29u       /* to one of the K_WORDs from item TO on, by X */
/* Four bytes: how far item TO is behind the first word, item X. With FLAG_ABSOLUTE eight
 * bytes: its address, by the relocation OFFSET. */
#define K_WORD 30u
#define K_COPY 31u  /* copies VALUE bytes to BASE + OFFSET from X + Y */
#define K_CLEAR 32u /* clears VALUE bytes at BASE + OFFSET */
#define K_THREAD 33u /* TO = the address of a thread's symbol, by the relocation INDEX */
#define K_VECTOR 34u /* DETAIL is MX_, BASE the third operand, VALUE its constant */
#define K_SWITCH_STACK 35u /* the whole of zx_context_switch */
#define K_ALLOCATE 36u     /* TO = the address of X bytes below Y or the frame. The stack
                              ends VALUE bytes further down. */
/* Keeps the next item from crossing the end of a line of LINE bytes and from ending there,
 * if it has at most MOST_PAD bytes. Processors of the Skylake family run a jump that does
 * so without their cache of decoded instructions (Intel, "Mitigations for Jump Conditional
 * Code Erratum"). machine_places in machine/rules.c finds out how many bytes that takes. */
#define K_PAD 37u
#define MOST_PAD 16u
#define LINE 32u

#define FLAG_TEST 1u
#define FLAG_NOT 2u /* K_BRANCH: goes there if the comparison is false */
#define FLAG_RBP 4u /* AT_FRAME counts from rbp, because the function moves rsp */
/* The index, or X of K_TABLE, is an i32 whose upper half is clear in a register. */
#define FLAG_NARROW 8u
/* MI_OFFSET is a relocation: the address of a symbol as a number of 32 bits. BASE can be
 * AT_NONE then. */
#define FLAG_ABSOLUTE 16u
/* Byte comparison of memory X with a number, or of X with memory Y. */
#define FLAG_BYTE 32u

/* The operations of K_ALU are the numbers of their opcodes. */
#define A_ADD 0u
#define A_OR 1u
#define A_AND 4u
#define A_SUB 5u
#define A_XOR 6u
#define A_MUL 8u

#define F_ADD 8u
#define F_MUL 9u
#define F_SUB 12u
#define F_DIV 14u
#define F_SQRT 1u
#define F_AND 4u /* and F_XOR: with 16 bytes in memory */
#define F_XOR 7u

#define B_CLZ 0u
#define B_CTZ 1u
#define B_POPCOUNT 2u
#define B_BSWAP 3u
#define B_BSWAP16 4u
#define B_HIGH 5u
#define B_UHIGH 6u
#define B_FLOAT_NEGATE 7u
#define B_FLOAT_ABS 8u
#define B_COPYSIGN 9u

/* Words that the rules give back for each relocation: where its four bytes are, and how
 * many bytes of the instruction follow them. */
#define RELOCATION_WORDS 2u

/* What is known about the jump of an item, in `notes`. */
#define NOTE_NEAR 1u    /* It goes no further than 127 bytes. */
#define NOTE_NOTHING 2u /* It goes to what follows anyway. */
#define NOTE_ERROR 4u   /* The rules have no code for the item. */
#define NOTE_SAVED_SHIFT 8u /* the bytes that a near jump saves */

#define MODE_SIZE 0u
#define MODE_WRITE 1u
#endif
