#ifndef ZIRAN_C99_FRONTEND_H
#define ZIRAN_C99_FRONTEND_H

#include "../../core/frontend.h"

/* C99 frontend: lexer, preprocessor, parser, type algebra and ZX lowering.
 * The frontend compiles portable C99 into real ZX instructions without new
 * opcodes, so the native interpreter and the browser engine execute the same
 * image bytes with the same semantics. Unsupported constructs fail with the
 * exact source location; the frontend never substitutes another backend. */

typedef struct CRecord CRecord;
typedef struct CMember CMember;
typedef struct CEnum CEnum;
typedef struct CEnumerator CEnumerator;
typedef struct CType CType;
typedef struct CVar CVar;
typedef struct CExpr CExpr;
typedef struct CStmt CStmt;
typedef struct CScope CScope;
typedef struct CFn CFn;
typedef struct C99 C99;
typedef struct CHide CHide;

/* What attributes and specifiers say about a declaration of C for Linux. */
typedef struct {
  size_t align;          /* at least this many bytes, or 0 */
  const char *link_name; /* from __asm__("name") */
  unsigned char packed, weak, hidden, used, thread_local_object;
  unsigned char is_inline, always_inline, never_inline, cold;
  unsigned char never_returns, returns_twice;
  unsigned char vector_bytes;
} CAttributes;

struct CMember {
  const char *name;
  CType *type;
  size_t offset;
  int bit_field;
  unsigned bit_width, bit_offset;
  size_t line;
  size_t align; /* from an attribute, or 0 */
  unsigned char packed;
  unsigned char in_union; /* a promoted field of an anonymous union */
  CMember *next;
};

struct CRecord {
  const char *tag;
  int is_union;
  int complete;
  size_t size, align;
  unsigned char packed; /* attributes of C for Linux */
  size_t least_align;
  CMember *members;
  CMember *fields; /* Named members, including promoted anonymous fields. */
  CRecord *next;
  C99 *unit;
  CRecord *linked_match; /* First exact partner verified after parsing. */
  CRecord **linked_units;
};

struct CEnumerator {
  const char *name;
  long long value;
  CEnumerator *next;
  size_t line;
};

struct CEnum {
  const char *tag;
  size_t count;
  CEnumerator *members;
};

/* Arithmetic kinds carry width and signedness for the portable target. */
enum {
  C_VOID,
  C_BOOL,
  C_CHAR,
  C_SCHAR,
  C_UCHAR,
  C_SHORT,
  C_USHORT,
  C_INT,
  C_UINT,
  C_LONG,
  C_ULONG,
  C_LLONG,
  C_ULLONG,
  C_FLOAT,
  C_DOUBLE,
  C_FLOAT_IMAGINARY,
  C_DOUBLE_IMAGINARY,
  C_FLOAT_COMPLEX,
  C_DOUBLE_COMPLEX,
  C_POINTER,
  C_ARRAY,
  C_FUNCTION,
  C_RECORD,
  C_ENUM,
  C_VALUE,
  C_LONG_DOUBLE, /* only for C for Linux, and only to lay out memory */
  C_VECTOR       /* 16 bytes, only for C for Linux */
};

enum { C_QUAL_CONST = 1, C_QUAL_VOLATILE = 2, C_QUAL_RESTRICT = 4, C_QUAL_ATOMIC = 8 };

struct CType {
  int kind;
  int is_unsigned;
  unsigned qualifiers;
  CType *base;  /* pointer/array element and function return type */
  size_t count; /* array element count, 0 while incomplete */
  int variadic;
  CType **params;
  size_t *param_lines; /* per-parameter source line, for annotations */
  size_t param_count;
  CRecord *record;
  CEnum *enumeration;
  size_t align;    /* from an attribute, or 0 */
  int unspecified; /* a function type with () instead of its parameters, or an array
                      that says [0] */
  struct CExpr *length; /* of an array whose length the program calculates */
};

/* Token kinds: punctuation is its literal character code; keywords start at
 * 256 next to TOK_END. */
enum {
  C_TOK_END = TOK_END,
  C_TOK_NAME,
  C_TOK_PP_NUMBER,
  C_TOK_INT,
  C_TOK_FLOAT,
  C_TOK_STRING,
  C_TOK_CHAR,
  C_TOK_ARROW,
  C_TOK_INCREMENT,
  C_TOK_DECREMENT,
  C_TOK_SHIFT_LEFT,
  C_TOK_SHIFT_RIGHT,
  C_TOK_LOGICAL_AND,
  C_TOK_LOGICAL_OR,
  C_TOK_EQUAL,
  C_TOK_NOT_EQUAL,
  C_TOK_LESS_EQUAL,
  C_TOK_GREATER_EQUAL,
  C_TOK_PLUS_ASSIGN,
  C_TOK_MINUS_ASSIGN,
  C_TOK_STAR_ASSIGN,
  C_TOK_SLASH_ASSIGN,
  C_TOK_PERCENT_ASSIGN,
  C_TOK_AND_ASSIGN,
  C_TOK_OR_ASSIGN,
  C_TOK_XOR_ASSIGN,
  C_TOK_SHIFT_LEFT_ASSIGN,
  C_TOK_SHIFT_RIGHT_ASSIGN,
  C_TOK_ELLIPSIS,
  C_TOK_HASH_HASH,
  /* Keywords */
  C_KW_AUTO,
  C_KW_BREAK,
  C_KW_CASE,
  C_KW_CHAR,
  C_KW_CONST,
  C_KW_CONTINUE,
  C_KW_DEFAULT,
  C_KW_DO,
  C_KW_DOUBLE,
  C_KW_ELSE,
  C_KW_ENUM,
  C_KW_EXTERN,
  C_KW_FLOAT,
  C_KW_FOR,
  C_KW_GOTO,
  C_KW_IF,
  C_KW_INLINE,
  C_KW_NORETURN,
  C_KW_INT,
  C_KW_LONG,
  C_KW_REGISTER,
  C_KW_RESTRICT,
  C_KW_RETURN,
  C_KW_SHORT,
  C_KW_SIGNED,
  C_KW_SIZEOF,
  C_KW_STATIC,
  C_KW_STRUCT,
  C_KW_SWITCH,
  C_KW_TYPEDEF,
  C_KW_UNION,
  C_KW_UNSIGNED,
  C_KW_VOID,
  C_KW_VOLATILE,
  C_KW_WHILE,
  C_KW_BOOL,
  C_KW_COMPLEX,
  C_KW_IMAGINARY,
  C_KW_VALUE
};

/* Only quoted source literals need both decoded bytes and a spelling for
 * stringification. The arena keeps this record alive across header reuse. */
typedef struct {
  const char *spelling;
  size_t length;
  unsigned character;
} CQuoted;

typedef struct {
  int kind;
  short literal_kind;
  unsigned char blank; /* Whether a blank or a comment comes before it. */
  const char *text;
  size_t length;

  union {
    unsigned long long integer;
    double number;
    const CQuoted *quoted;
  } value;

  size_t line;
  size_t column; /* byte offset in the source line: NO_MARK separates */
  const char *file;
  struct CHide *hideset;
} CTok;

/* Whether a blank or a comment ends before byte I. */
static inline unsigned char c99_blank_before(const char *text, size_t i) {
  char last = i ? text[i - 1] : 0;
  return last == ' ' || (last >= '\t' && last <= '\r') ||
         (last == '/' && i > 1 && text[i - 2] == '*');
}

static inline unsigned long long c99_token_integer(const CTok *t) {
  return t->kind == C_TOK_CHAR ? t->value.quoted->character : t->value.integer;
}

enum {
  CX_INT,
  CX_FLOAT,
  CX_STRING,
  CX_NAME,
  CX_CALL,
  CX_INDEX,
  CX_MEMBER,
  CX_UNARY,
  CX_POSTFIX,
  CX_BINARY,
  CX_LOGICAL,
  CX_ASSIGN,
  CX_CONDITIONAL,
  CX_CAST,
  CX_COMMA,
  CX_SIZEOF_TYPE,
  CX_ALIGNOF_TYPE,
  CX_INITIALIZER,
  CX_DESIGNATED,
  CX_COMPOUND,
  CX_VA_ARG,
  CX_FRAME_ADDRESS,
  CX_BSWAP,
  CX_POPCOUNT,
  CX_CTZ,
  CX_ATOMIC_LOAD,
  CX_ATOMIC_STORE,
  CX_ATOMIC_FETCH,
  CX_ATOMIC_UPDATE,
  CX_ATOMIC_EXCHANGE,
  CX_ATOMIC_COMPARE,
  /* Only in C for Linux */
  CX_STATEMENTS, /* ({ ... }), whose value is that of the last statement */
  CX_BUILTIN     /* `op` is a CB_ */
};

enum {
  CB_VA_START,
  CB_VA_END,
  CB_VA_COPY,
  CB_CLZ,
  CB_UNREACHABLE,
  CB_TRAP,
  CB_PAUSE,
  CB_FENCE, /* `integer` is 0 for the processor and 1 for the compiler only */
  CB_SWITCH_STACK,
  CB_SAVED_REGISTERS, /* (void **save, void *load) */
  CB_OVERFLOW,        /* `integer` is '+', '-' or '*'. The third argument points to the
                         result, whose type is `cast`. */
  CB_SQRT,
  CB_ABS,
  CB_COPYSIGN,
  CB_IS_NAN,
  CB_IS_INFINITE,
  CB_IS_FINITE,
  CB_SIGN_BIT,
  CB_VECTOR, /* `integer` is the MX_ operation, `length` the number of registers */
  CB_LOAD_VECTOR,
  CB_STORE_VECTOR
};

struct CExpr {
  int kind;
  CType *type;
  int op;
  unsigned long long integer;
  double number;
  const char *text;
  size_t length;
  CType *cast;
  CExpr *a, *b, *c;
  CExpr *args;
  SourceModule *import;
  CExpr *next;
  CFn *bound_target;
  size_t line;
  const char *file;
  CStmt *body; /* compound literals reuse an initializer statement list */
};

enum {
  CS_BLOCK,
  CS_DECL,
  CS_EXPR,
  CS_IF,
  CS_WHILE,
  CS_DO,
  CS_FOR,
  CS_SWITCH,
  CS_CASE,
  CS_DEFAULT,
  CS_BREAK,
  CS_CONTINUE,
  CS_RETURN,
  CS_GOTO,
  CS_LABEL,
  CS_EMPTY
};

struct CStmt {
  int kind;
  CExpr *expr;
  CStmt *body, *else_body;
  CStmt *list; /* block statements, declaration variables, for clauses */
  CStmt *next;
  uint64_t case_value;
  uint64_t last_value; /* of GNU's case A ... B, with an `expr` */
  const char *text;
  size_t line;
  const char *file;
};

struct CVar {
  const char *name;
  CType *type;
  CExpr *init;
  uint32_t name_hash; /* parser's scope index; declaration order stays in next */
  int storage;        /* 0 automatic, 1 static, 2 extern, 3 typedef, 4 enum constant */
  long long enum_value;
  int slot; /* byte offset in static storage or a resumable automatic frame */
  int is_global;
  int defined;
  int tentative;
  size_t line;
  const char *file;
  C99 *unit;
  CVar *definition;
  struct CStatic *static_entry; /* set only while lowering this unit */
  int address_taken;
  int bound_context, reassigned;
  uint32_t context_slot;
  int reached;           /* a root or a body that can run references this object */
  uint32_t pointer_slot; /* typed module slot of a promoted static, or zero */
  uint32_t reg;          /* register or address register for automatic storage */
  struct CFn *function;  /* set when the declaration names a defined function */
  CAttributes attributes;
  unsigned char external; /* a declaration without `inline`, or with `extern` */
  CVar *next;
};

struct CScope {
  CScope *parent;
  CVar *vars;
  CVar **name_slots;
  size_t name_capacity, name_count;
  CRecord *records;
  CType *types;
  const char **type_names;
  struct CEnumTag *enums;
};

typedef struct CEnumTag {
  const char *name;
  CType *type;
  struct CEnumTag *next;
} CEnumTag;

enum { READS_UNKNOWN, READS_PENDING, READS_ONLY, READS_NOT };

struct CFn {
  const char *name;
  CType *type;
  CVar *params; /* parameter variables in declaration order */
  CStmt *body;
  size_t line;
  const char *file;
  int slot;
  int is_static;
  int defined;
  int index; /* ZX function index */
  /* The typed body shares index with the dynamic entry when the signatures
     match. Otherwise index holds an adapter that calls typed_index. */
  int typed;
  uint32_t typed_index;
  unsigned char direct_sites; /* local call sites, saturated at two */
  unsigned char number_entry; /* one numeric signature for direct and public calls */
  int reached; /* a root or a body that can run references this function */
  uint32_t bound_entry;
  int needs_closure;   /* exported, used as a value or called by a runtime hook */
  int saves_context;   /* calls setjmp in this activation */
  int reads_arguments; /* calls zxv_arguments: no fixed arity in the image */
  struct CJumpFlow *jump_flow; /* closed executable call graph */
  int only_reads;              /* READS_: see only_reads.h */
  int inline_cost;             /* see inline.h; 0 before it is known */
  CFn *next;
};

typedef struct CExport {
  const char *name;
  CExpr *call;
  struct CExport *next;
} CExport;

/* Declared-type annotations (ZX_OPTIONAL, ZX_ARRAY, ZX_STRING_INDEX,
   ZX_NUMBER_INDEX, ZX_UNDEFINED, ZX_NULL, ZX_VOID, ZX_ANY, ZX_UNKNOWN,
   ZX_STRING, ZX_NUMBER, ZX_BOOLEAN, ZX_BYTES, ZX_TRUE, ZX_FALSE,
   ZX_READONLY, ZX_NAME): recorded by the preprocessor where the macro
   expands, because the expansion itself is empty in a plain C build.
   ZX_NAME carries the declared public spelling of a member whose C
   name had to differ (C reserved words, spellings the frontend cannot
   parse); the mapper renames the record field to it. */
typedef struct CAnnotation {
  const char *name;
  const char *value; /* the ZX_NAME argument, without its quotes */
  size_t line;
  unsigned char used; /* consumed by the declared-type mapper */
  struct CAnnotation *next;
} CAnnotation;

struct C99 {
  Frontend *frontend;
  SourceModule *module;
  CTok *tokens;
  const CTok **input; /* expanded order, borrowing unchanged lexer tokens */
  Arena replacements;
  size_t count, capacity_tokens;
  const CTok **at; /* parser cursor, ending at the uncounted end token */
  CScope *scope;
  CFn *functions;
  struct CLinkIndex *link_index, *local_functions;
  CFn *initializer;
  CFn *view_address;
  CFn *page_address, *page_span;
  CFn *alt_frame;
  CExport *exports;
  const char *type_source; /* joined zxv_type_source declaration text */
  const char *function_name;
  size_t file_static_bytes;
  uint32_t function_base, function_count, reserved_slots;
  unsigned helper_mask; /* reachable dynamic closure factories and bodies */
  int storage_hint;     /* parse_type_name records the storage class here */
  CExpr *next_expr;
  CStmt *next_stmt;
  CVar *next_var;
  CScope *next_scope;
  size_t expr_left, stmt_left, var_left, scope_left;
  size_t line;
  const char *file;
  CVar *return_slot;
  CScope *file_scope;       /* set by c99_parse; lowering walks it for globals */
  CAnnotation *annotations; /* declared-type markers in source order */
  int declared_public;      /* zxv_declared_public seen in the module initializer */
  int returns_status;       /* the function returns something other than zero */
  int separate_main;        /* the entry has to call main instead of being it */
  int uses_value_api;       /* Dynamic values may need shared prototype makers. */
  int data_startup; /* closed executable with only data initialization in this unit */
  int measure_names;
  /* C for Linux on x86-64 instead of ZX: real addresses, a size_t of 64 bits, the
     system's headers and GNU's extensions. See machine.h. 2: as in strict ISO C, where
     ??( in a text means [. */
  int linux_c;
  int may_alias;          /* the file has the attribute of that name */
  CAttributes attributes; /* of the declaration that is being read */
  unsigned anonymous_count;
  unsigned char pending_packed; /* attributes between `struct` and its tag */
  size_t pending_align;
  uint64_t name_lookups, name_probes;
};

void c99_frontend(C99 *c);
unsigned c99_scalar(C99 *, const char *, size_t, size_t *);
void c99_lex(C99 *c, const char *path, const char *text, size_t length);
/* Reads the token at byte `at` of a text whose lines c99_lex has joined, with the line
   and file of `c`, and returns where it ends. */
size_t c99_lex_one(C99 *c, const char *path, const char *text, size_t length, size_t at,
                   CTok *token);

enum { C99_TEXT_LEFT, C99_TEXT_READ, C99_TEXT_BROKEN };

/* Set by gpu/c99_tokens.c for --gpu. Appends the tokens of a text whose lines are
   joined and returns C99_TEXT_READ. After C99_TEXT_LEFT, c99_lex reads the text itself,
   and after C99_TEXT_BROKEN it reports the open quote or comment. */
extern int (*c99_text_reader)(C99 *, const char *path, const char *text, size_t length);
_Noreturn void c99_error(C99 *c, size_t line, const char *file, const char *format,
                         ...);
void c99_free_headers(Frontend *f);
void c99_preprocess(C99 *c);
void c99_main_arguments(C99 *c);
CType *c99_new_type(C99 *c, int kind);
CType *c99_int_type(int kind);
int c99_is_complex(CType *);

static inline int c99_is_imaginary(CType *t) {
  return t->kind == C_FLOAT_IMAGINARY || t->kind == C_DOUBLE_IMAGINARY;
}

static inline int c99_is_nonreal(CType *t) {
  return (unsigned)t->kind - C_FLOAT_IMAGINARY <= C_DOUBLE_COMPLEX - C_FLOAT_IMAGINARY;
}

static inline CType *c99_component_type(CType *t) {
  return c99_int_type(
      t->kind == C_FLOAT_IMAGINARY || t->kind == C_FLOAT_COMPLEX ? C_FLOAT : C_DOUBLE);
}

int c99_integer_literal(C99 *c, CExpr *e, uint64_t *bits);
int c99_is_integer(CType *t);
int c99_is_wide_integer(CType *t);
int c99_number_token(CTok *t);
int c99_is_arithmetic(CType *t);
int c99_is_scalar(CType *t);
size_t c99_width(CType *t);
size_t c99_align(CType *t);
size_t c99_sizeof(C99 *c, CType *t);
CType *c99_size_type(C99 *c);
CType *c99_difference_type(C99 *c);
void c99_complete_record(C99 *c, CRecord *record);
CType *c99_promote(C99 *c, CType *t);
CType *c99_usual(C99 *c, CType *a, CType *b);
int c99_compatible_type(CType *left, CType *right, int same_unit);
CExpr *c99_string_initializer(CType *type, CExpr *init);
Node *c99_print_program(C99 *);
void c99_parse(C99 *c);
int c99_reach_local(C99 *c);
void c99_prepare(C99 *c, int reached);
int c99_function_index(void *c, const char *name);
int c99_only_reads(void *c, const char *name);
void c99_lower(C99 *c);
Type *c99_host_type(Frontend *f, CType *t);

#endif
