/* What the processor and the GPU agree on for machine code: see gpu/x86.h. This file
 * is read as C99 and as GLSL, so it holds nothing but numbers. */
#ifndef ZIRAN_GPU_X86_LAYOUT
#define ZIRAN_GPU_X86_LAYOUT

/* An item is a small piece of work: mostly one operation of a function. Its words: */
#define ITEM_WORDS 8u
#define ITEM_KIND 0u
#define ITEM_TO 1u /* the register it writes, or NO_REGISTER */
#define ITEM_X 2u
#define ITEM_Y 3u
#define ITEM_Z 4u
#define ITEM_FUNCTION 5u
#define ITEM_LINE 6u
#define ITEM_DATA 7u
#define NO_REGISTER 0xffffffffu
#define NO_ITEM 0xffffffffu

/* ITEM_KIND also holds the type of the operands and the result, which of X, Y and Z are
 * registers (a bit each), whether it calls a function, and a detail of its kind. */
#define ITEM_TYPE_SHIFT 8u
#define ITEM_RESULT_SHIFT 11u
#define ITEM_OPERANDS_SHIFT 14u
#define ITEM_CALLS_SHIFT 17u
#define ITEM_DETAIL_SHIFT 24u

/* Words of a function. */
#define FUNCTION_WORDS 8u
#define FUNCTION_HEAD 0u  /* its first item */
#define FUNCTION_REGISTERS 1u
#define FUNCTION_BASE 2u  /* its first register among those of all functions */
#define FUNCTION_ARITY 3u
#define FUNCTION_OUT 4u   /* words it needs to pass arguments */
#define FUNCTION_RESULT 5u
#define FUNCTION_ID 6u    /* its number in the image */
#define FUNCTION_CALLS 7u /* 0 when it calls no compiled function */

/* What the GPU finds out about an item, in `needs`. */
#define NEED_FRAME 1u    /* A later item reads the result from its home or the frame. */
#define NEED_VALUE 2u    /* The next item reads it where the operation left it. */
#define NEED_FLAGS 4u    /* The next item reads the flags of a comparison. */
#define NEED_NEAR 8u     /* The jump goes no further than 127 bytes. */
#define NEED_NOTHING 16u /* The jump goes to what follows anyway. */
#define NEED_SAVED_SHIFT 8u /* the bytes that a near jump saves */

/* Words of what the GPU finds out about a function. */
#define FACT_WORDS 8u
#define FACT_COST 0u     /* what keeping a value in a caller-saved register costs */
#define FACT_ENTRY 0u    /* then, where the entry for the runtime is in the section */
#define FACT_SAVED 1u    /* callee-saved registers it uses, a bit each */
#define FACT_VOLATILE 2u /* caller-saved registers it uses */
#define FACT_FLOATS 3u   /* xmm registers it uses */
#define FACT_FRAME 4u    /* bytes of its frame */
#define FACT_KEPT 5u     /* where the frame keeps caller-saved registers */
#define FACT_OWN 6u      /* where it keeps callee-saved ones */
#define FACT_ERROR 7u    /* an item that has no code, plus one */

/* Kinds of items in functions whose values are all numbers. */
#define KIND_ENTRY 1u   /* the entry that the runtime calls, */
#define KIND_TAKE 2u    /* which takes parameter X from the runtime's array, */
#define KIND_ENTERED 3u /* then calls the function and stores its result */
#define KIND_HEAD 4u    /* the entry for compiled callers */
#define KIND_TAIL 5u
#define KIND_CONST 6u /* X and Y are the low and high word, DATA its place */
#define KIND_ARGUMENT 7u
#define KIND_MOVE 8u
#define KIND_INTEGER 9u
#define KIND_FLOAT 10u
#define KIND_COMPARE 11u
#define KIND_CONVERT 12u
#define KIND_SELECT 13u
#define KIND_NOT 14u
#define KIND_GLOBAL_GET 15u /* Y module, Z slot */
#define KIND_GLOBAL_SET 16u /* X value, Y module, Z slot */
#define KIND_LOAD 17u
#define KIND_STORE 18u
#define KIND_MEMORY 19u
#define KIND_PASS 20u   /* X is an argument for word Y of the frame, DATA 1 to widen it */
#define KIND_CALL 21u   /* Z the head of the function */
#define KIND_BRIDGE 22u /* Z the number of a function without machine code, Y its arity */
#define KIND_JUMP 23u   /* Z the item it goes to */
#define KIND_BRANCH 24u /* goes to Z when X is false */
#define KIND_RETURN 25u

/* Kinds of items in functions with dynamic values. The bit for operand K, among those
 * that say which operands are registers, here says that the plan is sure of its tag, or
 * that it is an integer constant. */
#define KIND_START 32u /* X saved registers, Y private slots, Z retry item or zero */
#define SAVE_LOCALS 1u
#define SAVE_ARGUMENTS 2u
#define SAVE_STRINGS 4u
#define SAVE_MEMORY 8u
#define KIND_RETRY 33u /* return to the caller before a managed operation */
#define KIND_VALUE 34u  /* X and Y are the low and high word, DETAIL the tag */
#define KIND_STRING 35u /* X its number */
#define KIND_COPY 36u   /* DETAIL is the tag, or TAG_UNKNOWN */
#define KIND_GIVEN 37u  /* argument Y */
#define KIND_LOCAL_GET 38u
#define KIND_LOCAL_SET 39u /* X value, Y local */
#define KIND_SLOT_GET 40u  /* Y module, Z slot */
#define KIND_SLOT_SET 41u
#define KIND_CAPTURE_GET 42u
#define KIND_CAPTURE_SET 43u
#define KIND_MATH 44u
#define KIND_ORDER 45u
#define KIND_UNBOX 46u /* DETAIL is the tag that X must have */
#define KIND_OPPOSITE 47u
#define KIND_CHOOSE 48u
#define KIND_WORD 49u
#define KIND_WORD_ORDER 50u
#define KIND_CHANGE 51u
#define KIND_READ 52u
#define KIND_WRITE 53u
#define KIND_EMPTY 54u      /* clears Y registers from X on */
#define KIND_GIVE 55u       /* X is argument Y of the next call */
/* Both calls use DATA for the first argument register, NO_REGISTER for stack. */
#define KIND_CALL_VALUE 56u /* X the function, Y how many arguments */
#define KIND_CALL_ID 57u    /* Z the number of the function */
#define KIND_HELPER 58u
#define KIND_GO 59u     /* Z the item it goes to. DETAIL is 1 for a jump back, from */
                        /* operation Y to operation X. */
/* For WHEN the X and Y operand bits mean boolean and numeric tests. */
#define KIND_WHEN 60u   /* X false goes to Z. Y for flags alone, DETAIL for backedge. */
#define KIND_ANSWER 61u /* X has the result */
#define KIND_TAG 62u    /* the signed tag of X as a number */
#define KIND_SAME 63u   /* storage equality of X and Y as a number */
#define KIND_INDEX 64u  /* X array, Y key. DETAIL 1 constant Z, 2 integral Y */
/* LENGTH and UNIT restore the builtin on a miss when Z names its operands.
 * DETAIL then names its helper. */
#define KIND_LENGTH 65u    /* X receiver */
#define KIND_HEAP_TEST 66u /* X has tag DETAIL and heap kind Y */
#define KIND_UNIT 67u      /* X text, Y index */
#define KIND_RESULT_TYPE 68u /* declared result of closure X or -1 */

/* ITEM_DATA of these is where the operands for the runtime are, behind their number, and
 * the upper byte of ITEM_LINE says which function takes them: that of an operation, or
 * one below. */
#define HELPER_SHIFT 24u
#define LINE_MASK 0x00ffffffu
/* A number in the data, at this offset, in place of a register. */
#define POOLED 0x80000000u

/* Portable types, as in zx/wire.h. */
#define TYPE_VOID 0u
#define TYPE_BOOL 1u
#define TYPE_I32 4u
#define TYPE_I64 5u
#define TYPE_F32 6u
#define TYPE_F64 7u

/* Operations, memory operations and tags of values that the rules name. */
#define OP_ADD 12u
#define OP_SUB 13u
#define OP_MUL 14u
#define OP_SDIV 15u
#define OP_UDIV 16u
#define OP_SREM 17u
#define OP_UREM 18u
#define OP_DIV 19u
#define OP_FREM 20u
#define OP_BAND 21u
#define OP_BOR 22u
#define OP_XOR 23u
#define OP_SHL 24u
#define OP_LSHR 25u
#define OP_ASHR 26u
#define OP_NEG 28u
#define OP_FLOOR 66u
#define OP_CEIL 67u
#define OP_TRUNC 68u
#define OP_SQRT 69u
#define MEMORY_ENTER 8u
#define MEMORY_LEAVE 9u
#define TAG_VOID 0u
#define TAG_NUMBER 1u
#define TAG_BOOLEAN 2u
#define TAG_STRING 3u
#define TAG_ARRAY 4u
#define TAG_FUNCTION 6u
#define TAG_CELL 8u
#define TAG_WORD 0xffffffecu /* -20 */
#define TAG_UNKNOWN 255u

/* Places in the runtime's records. */
#define CONTEXT_CLOSURE 16u
#define CONTEXT_LINE 48u
#define CONTEXT_STRINGS 96u
#define CONTEXT_MODULES 104u
#define MODULE_BYTES 48u
#define MODULE_GLOBALS 24u
#define HEAP_BUILTIN 10u
#define HEAP_LENGTH 16u
#define HEAP_DATA 32u
#define HEAP_ITEMS 40u
#define HEAP_PROTOTYPE 48u

/* The start of the code section: constants, then a jump to each runtime function. */
#define CODE_SIGN64 0u
#define CODE_SIGN32 16u
#define CODE_TWO63 32u
#define CODE_TWO32 40u
#define CODE_LOW63 48u
#define CODE_ONE 56u
#define CODE_STUBS 64u
#define STUB_BYTES 8u

#define CALL_TYPED_CALLS 0u
#define CALL_TYPED_MEMORY 1u
#define CALL_TYPED_I32 2u
#define CALL_TYPED_I64 3u
#define CALL_TYPED_TRAP 4u
#define CALL_TYPED_CALL 5u
#define CALL_MEMORY 6u
#define CALL_MEMORY_COPY 7u
#define CALL_MISSING_RETURN 8u
#define CALL_FMOD 9u
#define CALL_FMODF 10u
#define CALL_FLOOR 11u
#define CALL_CEIL 12u
#define CALL_TRUNC 13u
#define CALL_FLOORF 14u
#define CALL_CEILF 15u
#define CALL_TRUNCF 16u
#define CALL_SAME 17u
#define CALL_COUNT 18u

/* Then the functions for dynamic values. The first are those of the operations. */
#define CODE_HELPERS 208u
#define HELPER_BYTES 16u
#define HELPER_TRUTH 128u
#define HELPER_BACKEDGE 129u
#define HELPER_POLL 130u
#define HELPER_CALL 131u
#define HELPER_CALL_ID 132u
#define HELPER_RESULT_TYPE 133u
#define HELPER_GET_ITEM 134u /* These get their operands, */
#define HELPER_SET_ITEM 135u
#define HELPER_GET_LENGTH 136u
#define HELPER_GET_FIELD 137u /* and these remember a place, too. */
#define HELPER_SET_FIELD 138u
#define HELPER_COUNT 139u

/* What one run over the items does. */
#define MODE_SIZE 0u /* only counts the bytes of each item */
#define MODE_WRITE 1u

#endif
