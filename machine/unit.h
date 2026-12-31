#ifndef ZIRAN_MACHINE_UNIT_H
#define ZIRAN_MACHINE_UNIT_H
#include <stddef.h>
#include <stdint.h>

/* C for Linux on its way from the C reader to machine code. A MachineUnit is one C
 * file: symbols, their data and functions of typed operations on registers. There is no
 * ZX runtime below this code: addresses are real, and a pointer is an i64.
 *
 * A register is a number in one function. Any operation may write it again. Registers
 * 0 to parameter_count - 1 hold the parameters. The generator chooses processor
 * registers, addressing modes and which functions to build into their callers. */

/* The type of a register. Narrower integers live in an i32, extended as in C. */
enum { MT_VOID, MT_I32, MT_I64, MT_F32, MT_F64, MT_V128, MT_TYPES };

/* Kinds of a load. The narrow ones extend to an i32. */
enum {
  ML_U8,
  ML_S8,
  ML_U16,
  ML_S16,
  ML_I32,
  ML_I64,
  ML_F32,
  ML_F64,
  ML_V128,
  ML_KINDS
};

/* Kinds of a store. */
enum { MS_I8, MS_I16, MS_I32, MS_I64, MS_F32, MS_F64, MS_V128, MS_KINDS };

/* Comparisons. The result is an i32, 0 or 1. Those of floats are false for a NaN except
 * MC_NE. Floats use the signed ones. */
enum {
  MC_EQ,
  MC_NE,
  MC_LT,
  MC_LE,
  MC_GT,
  MC_GE,
  MC_ULT,
  MC_ULE,
  MC_UGT,
  MC_UGE,
  MC_KINDS
};

/* Conversions: from the type of `a` to the type of `to`. */
enum {
  MV_SIGN,        /* i32 to i64, signed */
  MV_ZERO,        /* i32 to i64, unsigned */
  MV_WRAP,        /* i64 to i32 */
  MV_S8,          /* the low 8 bits, signed, within an i32 or i64 */
  MV_S16,         /* the low 16 bits, signed */
  MV_S32,         /* the low 32 bits of an i64, signed */
  MV_SIGNED,      /* integer to float */
  MV_UNSIGNED,    /* unsigned integer to float */
  MV_TO_SIGNED,   /* float to integer, toward zero. Values outside are undefined. */
  MV_TO_UNSIGNED, /* float to unsigned integer */
  MV_FLOAT,       /* between f32 and f64 */
  MV_BITS,        /* the same bits: i32 and f32, i64 and f64 */
  MV_KINDS
};

/* Atomic operations, all sequentially consistent. A load is an ordinary one, which also
 * does for the weaker orders. `to` gets what was there before, extended with zeros, or
 * is MACHINE_NONE. */
enum {
  MA_LOAD,
  MA_STORE,
  MA_EXCHANGE,
  MA_ADD,
  MA_SUB,
  MA_AND,
  MA_OR,
  MA_XOR,
  MA_COMPARE, /* stores b if memory holds c */
  MA_KINDS
};

/* Operations. `type` is the type of the operands unless it says otherwise. */
enum {
  MO_NOTHING,
  MO_CONST, /* to = value, whose bits are those of the type */
  MO_COPY,  /* to = a */
  /* Integers and floats */
  MO_ADD,
  MO_SUB,
  MO_MUL,
  MO_DIV, /* signed, or of floats */
  MO_UDIV,
  MO_REM,
  MO_UREM,
  MO_AND,
  MO_OR,
  MO_XOR,
  MO_SHL, /* The count is an i32 and taken modulo the width. */
  MO_SHR,
  MO_SAR,
  MO_ROTL,
  MO_NEG,
  MO_NOT,     /* every bit */
  MO_COMPARE, /* to = a KIND b, an i32 */
  MO_CONVERT, /* KIND says how; `type` is that of a, `result` that of to */
  MO_SELECT,  /* to = a ? b : c. a is an i32, `type` that of b and c. */
  MO_SQRT,
  MO_ABS,      /* of a float */
  MO_COPYSIGN, /* the size of a with the sign of b */
  MO_CLZ,      /* undefined for 0, like the next one */
  MO_CTZ,
  MO_POPCOUNT,
  MO_BSWAP,    /* KIND is the number of bytes: 2, 4 or 8 */
  MO_HIGH,     /* the high half of the signed product */
  MO_UHIGH,    /* the high half of the unsigned product */
  MO_OVERFLOW, /* to = a OP b wraps, c is the register that gets 0 or 1. KIND is
                  MF_: which operation. `type` says the width. */
  /* Memory */
  MO_SYMBOL, /* to = address of symbol a, plus value */
  MO_STACK,  /* to = address of stack object a, plus value */
  MO_LOAD,   /* to = the KIND at a + value. `type` is that of `to`. */
  MO_STORE,  /* the KIND at a + value = b. `type` is that of b. */
  MO_MOVE,   /* copies VALUE bytes from b to a, which do not overlap unless equal.
                KIND is the base-2 logarithm of their alignment. */
  MO_FILL,   /* sets VALUE bytes from a to the byte KIND */
  MO_ATOMIC, /* KIND at address a with b and c. `size` is 1, 2, 4 or 8 bytes. */
  MO_FENCE,  /* KIND 0: for the processor and the compiler, 1: for the compiler only */
  MO_PAUSE,
  MO_FRAME_ADDRESS, /* to = the address of this function's frame, an i64 */
  /* Control. Targets are labels. */
  MO_JUMP,        /* to label a */
  MO_BRANCH,      /* to label b if a is not 0, else to label c. a is an i32 or i64. */
  MO_SWITCH,      /* a is an i32 or i64. b is the index of a MachineSwitch. */
  MO_CALL,        /* a is a symbol, b the index of a MachineCall */
  MO_CALL_VALUE,  /* a is a register with the address, b the index of a MachineCall */
  MO_RETURN,      /* a is the result, or MACHINE_NONE. With KIND 1, a and b are the
                     halves of a struct and not its address. */
  MO_UNREACHABLE, /* nothing gets here */
  MO_TRAP,        /* __builtin_trap */
  MO_VA_START,    /* fills the 24 bytes of a va_list at address a */
  /* For a function that does nothing else, with the parameters void **save, void *load:
   * pushes rbp, rbx, r12, r13, r14 and r15, stores rsp at `save`, continues with `load`
   * as rsp, pops the six registers and returns there. */
  MO_SWITCH_STACK,
  /* Stores rbx, rbp, r12, r13, r14 and r15, 8 bytes each, at address a. A garbage
   * collector finds there what only lives in a register that calls keep. */
  MO_SAVED_REGISTERS,
  /* to = the address of a bytes on the stack, a multiple of 16. a is an i64. The bytes
   * are right below those at the address b, which an earlier MO_ALLOCATE of the
   * function gave, or below the frame if b is MACHINE_NONE. Everything below is gone.
   */
  MO_ALLOCATE,
  /* Vectors of 128 bits: KIND is MX_, and `value` its constant if it has one. */
  MO_VECTOR,
  /* to = the second half of the struct that the last call gave, which itself has the
   * first half as its result. VALUE is the register, 0 for rax or xmm0, 1 for xmm1 and
   * 2 for rdx. halves.c makes these. */
  MO_SECOND,
  MO_OPERATIONS
};

enum { MF_ADD, MF_SUB, MF_MUL, MF_UADD, MF_USUB, MF_UMUL };

/* The vector operations that Ziran's C files use. Add to them as needed. */
enum {
  MX_SET1_8, /* to = 16 copies of the i32 a */
  MX_SET1_32,
  MX_ZERO,
  MX_EQUAL_8, /* pcmpeqb */
  MX_OR,
  MX_AND,
  MX_XOR,
  MX_ADD_32,
  MX_ADD_64,
  MX_MASK_8,     /* to = pmovmskb a, an i32 */
  MX_SHUFFLE_32, /* pshufd a, value */
  MX_SHUFFLE_8,  /* pshufb: SSSE3 */
  MX_ALIGN_8,    /* palignr a, b, value: SSSE3 */
  MX_LOW_64,     /* punpcklqdq */
  MX_HIGH_64,    /* punpckhqdq */
  MX_SHA_ROUNDS, /* sha256rnds2 a, b, c */
  MX_SHA_WORDS1, /* sha256msg1 */
  MX_SHA_WORDS2, /* sha256msg2 */
  MX_ADD_F32,    /* addps and so on: a and b in each lane */
  MX_SUB_F32,
  MX_MUL_F32,
  MX_DIV_F32,
  MX_ADD_F64,
  MX_SUB_F64,
  MX_MUL_F64,
  MX_DIV_F64,
  MX_SUB_32,
  MX_SUB_64,
  MX_SET1_F32, /* to = a in each lane */
  MX_SET1_F64,
  MX_SET1_64,
  MX_PAIR_F64,   /* to = the floats a and b */
  MX_ADD_8,      /* paddb */
  MX_SUB_8,      /* psubb */
  MX_GREATER_8,  /* pcmpgtb, signed bytes */
  MX_DISTANCE_8, /* psadbw, two sums of eight unsigned byte differences */
  MX_FIRST_32,   /* movd, low i32 */
  MX_FIRST_F32,  /* to = the float in the lowest lane of a */
  MX_FIRST_F64,
  MX_SQRT_F64,    /* sqrtpd */
  MX_HIGH_F64,    /* unpckhpd: to = the high lanes of a and b */
  MX_COMPARE_F64, /* cmppd a, b, value: all bits of a lane or none */
  MX_KINDS
};

#define MACHINE_NONE UINT32_MAX
#define MACHINE_NARROW 0x80

typedef struct {
  unsigned char op, type, result, kind;
  unsigned char size;
  unsigned char is_volatile; /* of a load, store, move or fill */
  unsigned char aliases;     /* A load or store that may touch what one of another type
                                does: through a union, a char pointer or may_alias, or all
                                of them with -fno-strict-aliasing. Without this, those of
                                different sizes, or of an integer and a float, do not.
                                2: only what one of the same size does. */
  unsigned char apart;       /* A store and another access in the same loops never touch
                                the same bytes while these run if both have a number here
                                and not the same one. rows.c finds that out. */
  uint32_t line;
  uint32_t to; /* the register it writes, or MACHINE_NONE */
  uint32_t a, b, c;
  int64_t value;
} MachineOp;

/* Where System V (3.2.3) passes a parameter, an argument or a result. For a struct or
 * union, the register holds its address. */
enum { MP_NONE, MP_INTEGER, MP_FLOAT, MP_MEMORY };

typedef struct {
  uint32_t reg;            /* a call: the register with the value or address */
  unsigned char type;      /* MT_ of a scalar, or MT_VOID for a struct */
  unsigned char halves[2]; /* a struct: MP_ of its two halves, MP_NONE for no second
                              one, or MP_MEMORY first */
  unsigned char alignment;
  unsigned char narrow; /* a result of a call: MACHINE_NARROW and the ML_ of its type,
                           for _Bool, char and short. Else 0. */
  uint32_t size;        /* a struct: its bytes */
} MachineValue;

typedef struct {
  /* The result. Narrower integers than an int come back extended as `result.narrow`
   * says, also from functions of other compilers. For a struct, `reg` holds the address
   * where it goes, and `to` of the operation is MACHINE_NONE. MT_VOID with size 0 is no
   * result. */
  MachineValue result;
  uint32_t arguments; /* index of the first MachineValue */
  uint32_t count;
  uint32_t fixed;         /* arguments before the `...` */
  unsigned char variadic; /* or without a prototype */
  unsigned char twice;    /* setjmp and the like: it returns more than once */
  unsigned char never;    /* it does not return */
} MachineCall;

typedef struct {
  uint32_t first, count; /* its cases */
  uint32_t other;        /* the label of the default */
} MachineSwitch;

typedef struct {
  int64_t value;
  uint32_t label;
} MachineCase;

/* A variable, struct or array with an address. */
typedef struct {
  uint64_t size;
  uint32_t alignment;
  unsigned char kept;   /* No address leaves the function, if the reader knows it. */
  unsigned char passes; /* It only holds a struct for a call, see objects.c. */
} MachineObject;

typedef struct {
  uint32_t symbol;
  uint32_t parameter_count, register_count;
  MachineValue *parameters; /* `reg` is not used */
  MachineValue result;
  unsigned char *types; /* MT_ of each register */
  size_t type_capacity;
  MachineObject *objects;
  size_t object_count, object_capacity;
  MachineOp *code;
  size_t count, capacity;
  uint32_t *labels; /* the operation that each label stands before */
  size_t label_count, label_capacity;
  MachineCall *calls;
  size_t call_count, call_capacity;
  MachineValue *arguments;
  size_t argument_count, argument_capacity;
  MachineSwitch *switches;
  size_t switch_count, switch_capacity;
  MachineCase *cases;
  size_t case_count, case_capacity;
  uint32_t line; /* of the next operations */
  unsigned char variadic;
  unsigned char is_inline, always_inline, never_inline;
  unsigned char cold, never_returns;
} MachineFunction;

enum { MB_LOCAL, MB_GLOBAL, MB_WEAK };

enum { MD_UNDEFINED, MD_CODE, MD_CONST, MD_DATA, MD_ZERO, MD_TLS_DATA, MD_TLS_ZERO };

typedef struct {
  const char *name;      /* NULL for a constant without a name */
  unsigned char binding; /* MB_LOCAL, MB_GLOBAL or MB_WEAK */
  unsigned char place;   /* MD_. An undefined symbol is a function if is_function. */
  unsigned char is_function, is_thread_local, hidden;
  unsigned char
      is_near;       /* Another unit of the program defines it. machine.c says so. */
  uint32_t function; /* MD_CODE: its index */
  uint32_t alignment;
  uint64_t size;
  const unsigned char *bytes;            /* MD_CONST, MD_DATA and MD_TLS_DATA */
  uint32_t first_address, address_count; /* its pointers, see MachineAddress */
} MachineSymbol;

/* A pointer in data: 8 bytes at `offset` hold the address of `symbol` plus `addend`. */
typedef struct {
  uint64_t offset;
  uint32_t symbol;
  int64_t addend;
} MachineAddress;

/* A number with a symbol of its own among the constants. */
typedef struct {
  unsigned char *bytes; /* 16 of them, of which the symbol has the first SIZE */
  size_t size;
  uint32_t symbol;
} MachineNumber;

typedef struct {
  const char *file;
  MachineSymbol *symbols;
  size_t symbol_count, symbol_capacity;
  MachineAddress *addresses;
  size_t address_count, address_capacity;
  MachineFunction **functions;
  size_t function_count, function_capacity;
  MachineNumber *numbers; /* what the code reads from memory */
  size_t number_count, number_capacity;
} MachineUnit;

/* ---------- making a unit: machine/unit.c ---------- */

uint32_t machine_symbol(MachineUnit *, MachineSymbol);
uint32_t machine_address(MachineUnit *, MachineAddress);
/* The symbol of a constant of SIZE bytes, 4, 8 or 16, which repeats those of VALUE. */
uint32_t machine_number_symbol(MachineUnit *, size_t size, uint64_t value);
MachineFunction *machine_function(MachineUnit *, uint32_t symbol);
uint32_t machine_register(MachineFunction *, unsigned type);
uint32_t machine_object(MachineFunction *, uint64_t size, uint32_t alignment);
/* A label, which machine_place puts before the next operation. */
uint32_t machine_label(MachineFunction *);
void machine_place(MachineFunction *, uint32_t label);
/* Adds an operation and returns it, valid until the next one is added. */
MachineOp *machine_op(MachineFunction *, unsigned op, unsigned type, uint32_t to,
                      uint32_t a, uint32_t b);
uint32_t machine_call(MachineFunction *, MachineCall, const MachineValue *arguments);
uint32_t machine_switch(MachineFunction *, uint32_t other, const MachineCase *, size_t);
void machine_free(MachineUnit *);
/* NULL if the unit keeps the rules above, else what is wrong and where. */
const char *machine_check(const MachineUnit *);
/* Writes a unit as text, to look at. FILE is a FILE *. */
void machine_print(const MachineUnit *, void *file);

#endif
