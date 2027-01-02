#ifndef ZIRAN_SOURCE_H
#define ZIRAN_SOURCE_H
#include "compiler_image.h"
#include "library_requirements.h"
#include <setjmp.h>
#include <stdarg.h>

typedef struct Source Source;
typedef struct Node Node;
typedef struct Type Type;
typedef struct Symbol Symbol;
typedef struct Scope Scope;
typedef struct SourceModule SourceModule;
typedef struct Frontend Frontend;
typedef struct Allocation Allocation;
typedef struct FlowChange FlowChange;
typedef struct FlowDoubt FlowDoubt;
typedef struct Accessor Accessor;

/* Frontends which normalize syntax can map generated tokens back to the
 * original input without attaching a location to every syntax node. */
typedef struct {
  size_t offset, origin;
} SourcePoint;

enum { SOURCE_EARLIER_POINTS = 255 };

/* Locations from a single source pair can share the file pointers and list
 * link. The newest point stays in the header, earlier points in source order. */
typedef struct {
  size_t count;
  SourcePoint points[SOURCE_EARLIER_POINTS];
} SourcePoints;

typedef struct SourcePosition {
  struct SourcePosition *previous;
  const Source *generated;
  Source *original;
  size_t offset, origin;
  SourcePoints *earlier;
} SourcePosition;

static inline size_t source_point_count(const SourcePosition *p) {
  return p->earlier ? p->earlier->count + 1 : 1;
}

static inline SourcePoint source_point(const SourcePosition *p, size_t index) {
  if (p->earlier && index < p->earlier->count) {
    return p->earlier->points[index];
  }
  return (SourcePoint){p->offset, p->origin};
}

typedef struct {
  Allocation *allocations;
  jmp_buf *script_syntax;
  /* The same for the text of a file that only import() loads. MODULE_ERROR gets the
   * message, which is a warning for the build. */
  jmp_buf *module_syntax;
  char *module_error;
  /* Set while a file that the program may not need is tried: every error is
   * printed and returns here. */
  jmp_buf *trial;
  int trial_silent;
  char *script_error;
#ifdef __linux__
  struct PythonParser *python_parser;
#endif
  SourcePosition *positions;
  struct SourceDiagnostic *diagnostics;
  size_t diagnostic_count;
  int check_project, dependency_diagnostics;
  const char *diagnostic_root; /* Explicit noEmit source checked independently. */
  /* TypeScript project options. */
  int check_js, no_implicit_this, no_implicit_any, strict_null_checks;
  int jsx_preserve; /* Standalone TypeScript project with jsx: preserve. */
} Arena;

void *source_alloc(Arena *, size_t);
/* Zeroed space for up to length bytes of text and a trailing NUL. */
char *source_text_buffer(Arena *, size_t length);
char *source_text(Arena *, const char *, size_t);
void source_free(Arena *);

typedef struct SourceIgnoredLine {
  size_t start, end;
  struct SourceIgnoredLine *next;
} SourceIgnoredLine;

struct Source {
  const char *path, *text;
  size_t length;
  Arena *arena;
  int evaluates; /* 2 when the text can call eval, 1 when not, 0 when unknown. */
  int literal;   /* 1 for the text of a direct eval inside a member, 2 when invalid. */
  int evaluated; /* Text of eval or a Function constructor, which can be sloppy. */
  const char *const
      *excluded_globals; /* Builtins hidden from this source, null-ended. */
  /* Checked JavaScript declarations and type-only uses never participate in
   * executable lowering. Imports retain original source positions. */
  Node *jsdoc_types, *jsdoc_imports, *jsdoc_references;
  SourceIgnoredLine *ignored_lines;
  const char *jsx_factory; /* Leading @jsx namespace, empty when absent. */
};

int source_ignored_line(const Source *, size_t);

/* A recoverable type error still rejects the module before lowering. */
void source_diagnostic(Source *, size_t, const char *, ...);
void source_syntax_diagnostic(Source *, size_t, const char *, ...);
void source_range_diagnostic(Source *, size_t, size_t, const char *, ...);
_Noreturn void source_syntax_error(Source *, size_t, const char *, ...);
void source_finish_diagnostics(Arena *);
void source_discard_diagnostics(Arena *, size_t count);
_Noreturn void source_error(Source *, size_t, const char *, ...);
/* Reports a doubt about valid source text and goes on. */
void source_warning(Source *, size_t, const char *);

/* Files that a project declares as numbers are numbered from here, clear of the
 * small numbers a packager hands out. modules/react counts from it too. */
#define ZX_ASSET_NUMBER 1073741824

/* The private name of a JSON module whose members an import names. */
#define JSON_MODULE "[[Json"

enum { TOK_END = 256, TOK_NAME, TOK_NUMBER, TOK_STRING, TOK_OPERATOR, TOK_BIGINT };

typedef struct {
  int kind, line_break_before;
  const char *text;
  double number;
  size_t start, end, text_length;
  int escaped, invalid_before;
  int legacy;   /* A number that strict code cannot write, such as 010. */
  int unusable; /* A name with a character that no name can have. */
} Token;

typedef struct {
  /* Recognize an additional quoted literal or operator at token->start.
   * On success fill the token including its end offset. */
  int (*symbol)(Source *, Token *);
  int allow_leading_zero;
  int binary_exponents; /* Numbers such as 0x1.8p-3, whose text keeps its prefix. */
} LexerRules;

typedef struct {
  Source *source;
  size_t at, previous_end;
  Token token;
  const LexerRules *rules;

  /* Only complete .js programs have a checking mode. Embedded types and
   * generated scripts sharing the lexer do not inherit it. */
  enum { JS_NONE, JS_UNCHECKED, JS_CHECKED } js_mode;

  size_t jsdoc; /* Offset of the leading documentation comment body, or zero. */
} Lexer;

void lex_next(Lexer *);
int source_braced_escape(Source *, size_t *next, size_t to, size_t end, int tagged);
char *source_unescape(Source *, size_t, size_t, size_t *);
char *source_template(Source *, size_t, size_t, size_t *, int tagged);
int token_is(Lexer *, const char *);
int token_take(Lexer *, const char *);
void token_expect(Lexer *, const char *);
int lex_identifier_part(const Source *, size_t);
/* Whether POINT may stand in an ECMAScript identifier, or begin one if FIRST. */
int lex_identifier_point(uint32_t point, int first);

enum {
  N_BLOCK,
  N_IMPORT,
  N_EXPORT,
  N_TYPE,
  N_INTERFACE,
  N_VARIABLES,
  N_BIND,
  N_FUNCTION,
  N_EXPR,
  N_RETURN,
  N_IF,
  N_SWITCH,
  N_CASE,
  N_WHILE,
  N_DO,
  N_FOR_OF,
  N_FOR_IN,
  N_FOR,
  N_BREAK,
  N_CONTINUE,
  N_EMPTY,
  N_NAME,
  N_NUMBER,
  N_BIGINT,
  N_REGEXP,
  N_STRING,
  N_BOOL,
  N_NULL,
  N_UNDEFINED,
  N_ARRAY,
  N_OBJECT,
  N_PROPERTY,
  N_GET,
  N_INDEX,
  N_CALL,
  N_BINARY,
  N_UNARY,
  N_POSTFIX,
  N_CONDITIONAL,
  N_THROW,
  N_TRY,
  N_AWAIT,
  N_YIELD,
  N_JSX,
  N_JSX_EXPR,
  N_CAST,
  N_NON_NULL,
  N_PARAM,
  N_TYPE_NAME,
  N_TYPE_INTRINSIC,
  N_TYPE_ARRAY,
  N_TYPE_OBJECT,
  N_TYPE_FUNCTION,
  N_TYPE_PREDICATE,
  N_TYPE_UNION,
  N_TYPE_LITERAL,
  N_TYPE_TUPLE,
  N_TYPE_INDEX,
  N_TYPE_INHERITED_PARAMETER,
  N_TYPE_INITIALIZER,
  N_TYPE_BINDING,
  N_TYPE_PARAMETER,
  N_TYPE_CONDITIONAL,
  N_TYPE_INFER,
  N_TYPE_TEMPLATE,
  N_TYPE_QUERY,
  N_TYPE_INTERSECTION,
  N_TYPE_TUPLE_ITEM,
  N_TYPE_KEYOF
};

enum {
  F_EXPORT = 1,
  F_DEFAULT = 2,
  F_CONST = 4,
  /* Explicit variance of an N_TYPE_PARAMETER. */
  F_VARIANCE_IN = 1 << 20,
  F_VARIANCE_OUT = 1 << 21,
  F_OPTIONAL = 8,
  /* A statement of a module that belongs to the class declared before it. */
  F_CLASS_PART = 8,
  F_TYPE_ONLY = 16,
  F_ARROW = 32,
  F_THUNK = 64,
  /* N_JSX with a declared intrinsic or a string-valued tag. */
  F_JSX_ELEMENT = 1 << 20,
  F_CHECKED = 128, /* On a heritage clause: the declaration conforms to it. */
  F_ASSERTS = 256,
  F_ASYNC = 512,
  /* N_TRY generated for a using scope. Its catch always rethrows at disposal. */
  F_DISPOSAL_GUARD = 512,
  /* N_CALL registering the initializer of a using declaration. */
  F_USING_INITIALIZER = 1 << 21,
  F_SPREAD = 1024,
  F_REST = 2048,
  F_READONLY = 4096,
  F_CONSTRUCT = 8192,
  F_CLASS = 16384,
  F_WEB_SCRIPT = 32768,
  /* N_PROPERTY declared in a class, including ambient class declarations. */
  F_CLASS_MEMBER = 32768,
  F_OVERRIDE = 1 << 29,
  F_AMBIENT = 1 << 24,
  F_DEFINITE = 1 << 25,
  F_ABSTRACT = 1 << 26,
  F_PRIVATE = 1 << 27,
  F_PROTECTED = 1 << 28,
  F_NAMESPACE = 1 << 29,
  /* N_BINARY whose target stands in parentheses, so that it names no function. */
  F_GROUPED_TARGET = 1 << 27,
  /* N_BINARY saving a source return in a lowered generator. */
  F_GENERATOR_RETURN = 1 << 28,
  F_GENERATOR = 1 << 30,
  F_MAPPED = 1 << 23,
  /* A mapped property with an explicit -readonly modifier. */
  F_REMOVE_READONLY = 1 << 30,
  F_PARAMETER_PROPERTY = 1 << 22,
  F_NEW_TARGET = 1 << 21,
  F_DECORATOR = 1 << 20,
  /* N_CALL applying a TS member decorator through Object.apply. */
  F_MEMBER_DECORATOR = 1 << 15,
  F_OMITTED = 1 << 19,
  /* Only on an N_NAME read diagnosed by definite assignment checking. */
  F_UNASSIGNED_READ = 1 << 17,
  /* N_NAME referring to Object during class lowering. */
  F_INTRINSIC_OBJECT = 1 << 21,
  /* Untyped parameter of a function type, resolved in its type scope. */
  F_SIGNATURE_PARAMETER = 1 << 17,
  /* Only on an index signature's N_PROPERTY. */
  F_INVALID_INDEX_PARAMETER = 1 << 17,
  F_MISSING_INDEX_TYPE = 1 << 18,
  /* N_PROPERTY for a computed overload group without a method body. */
  F_MISSING_IMPLEMENTATION = 1 << 21,
  /* Generated N_CALL for a literal member. The call can itself be an array
   * element or argument, so it must never share the array hole flag. */
  F_LITERAL_DESCRIPTOR = 1 << 23,
  /* A method or accessor in a class or object literal. */
  F_METHOD_NAME = 1 << 18,
  F_TEMPLATE = 1 << 18,
  F_VAR = 1 << 17,
  /* Enum object (N_OBJECT), value shape (N_TYPE_OBJECT) or its merged type alias
     (N_TYPE). */
  F_ENUM = 1 << 17,
  /* Declaration name of the erased const enum value. */
  F_CONST_ENUM_NAME = 1 << 28,
  /* N_BIND for a computed enum member before reverse mapping. */
  F_ENUM_INITIALIZER = 1 << 20,
  F_CONST_ENUM_INITIALIZER = 1 << 21,
  /* N_NAME used as the value of an object literal shorthand property. */
  F_SHORTHAND = 1 << 23,
  /* N_NAME for a super reference already rejected by the class grammar. */
  F_INVALID_SUPER = 1 << 20,
  /* Synthetic N_CALL forwarding the implementation's parameters to its base. */
  F_FORWARD_CONSTRUCTOR = 1 << 27,
  /* A typed class factory whose instances use the actual prototype chain. */
  F_NULL_BASE = 1 << 28,
  /* N_AWAIT or N_FOR_OF in an invalid static initialization context. */
  F_STATIC_BLOCK = 1 << 22,
  /* Synthetic N_BINARY assignments to existing iteration targets. */
  F_FOR_IN_WRITE = 1 << 24,
  F_FOR_OF_WRITE = 1 << 25,
  /* Synthetic N_BINARY installation of a class method, distinct from a template. */
  F_METHOD_INSTALL = 1 << 26,
  /* Synthetic N_BINARY initialization of a class field, which names a function. */
  F_FIELD_VALUE = 1 << 21,
  /* N_GET such as Array.prototype whose reader names the one member it uses. */
  F_NAMED_MEMBER = 1 << 26,
  /* N_EMPTY carrying a non-ambient function overload declaration. */
  F_FUNCTION_SIGNATURE = 1 << 22,
  /* N_FUNCTION for a TypeScript getter, before its descriptor is built. */
  F_GETTER = 1 << 17,
  /* N_FUNCTION introduced by the function keyword, distinct from a method. */
  F_ORDINARY_FUNCTION = 1 << 23,
  /* Checked JavaScript function with no declared or contextual receiver. */
  F_JS_IMPLICIT_THIS = 1 << 25,
  /* N_PARAM with a JSDoc type, including inline annotations. */
  F_JS_DOCUMENTED = 1 << 25,
  /* On a private N_GET until the enclosing class resolves its slots. */
  F_PRIVATE_WRITE = 1 << 17,
  F_PRIVATE_UPDATE = 1 << 18,
  F_PRIVATE_RECEIVER = 65536,
  /* On a resolved JavaScript private N_GET with only a setter. */
  F_PRIVATE_NO_GETTER = 1 << 17,
  /* On N_FUNCTION this bit records strict code before body rewriting. */
  F_STRICT_BODY = 65536,
  /* Strictness at a possible direct eval call, before resolving its callee. */
  F_STRICT_EVAL = 65536,
  /* A Function constructor starts a new strictness context. */
  F_DYNAMIC_FUNCTION = 1 << 22,
  /* A function that Annex B hoists out of its block, or the script of a sloppy direct
   * eval. On N_EMPTY a variable that only an eval declares. */
  F_ANNEX_FUNCTION = 1 << 19,
  /* A hidden this parameter used as an import specifier. */
  F_IMPORT_RECEIVER = 1 << 18,
  /* N_IMPORT uses these bits only for resource bindings. */
  F_IMPORT_RESOURCE = 1 << 23,
  F_IMPORT_TEXT = 1 << 24,
  F_IMPORT_URL = 1 << 25,
  /* Reserved for frontend caches built against contract 2. */
  F_IMPORT_LIBRARY = 1 << 26,
  /* N_IMPORT and its namespace object use the deferred evaluation phase. */
  F_IMPORT_DEFER = 1 << 27,
  /* The project declares the file as a number: import its asset number. */
  F_IMPORT_ASSET = 1 << 22
};

/* Lists use next. a/b/c/d are kind-specific children; items is an owned list.
 * Bind/param: a=pattern,b=initializer,annotation=type. Function: items=params,
 * a=body,annotation=result. For: a=init,b=test,c=step,d=body.
 * For-of/in: a=declaration,b=source,d=body. Do: a=test,b=body.
 * Switch: a=value,b=one shared block with case labels. Case: a=test or NULL. */
enum { DIRECT_RESERVED = 2 };

/* The name that a member of a class or an object literal gives its function. KEY is
 * the evaluated expression of a computed name and SOURCE the written one. The record
 * of a key itself has no text and holds the register of its value. */
typedef struct {
  const char *prefix, *text;
  Node *key, *source;
  uint32_t value;
} MemberName;

_Static_assert(N_TYPE_KEYOF < 512, "node kinds must fit the signed 10-bit field");

struct Node {
  /* Keep the discriminant and small state in one word. Source offsets and
   * identifiers below retain their full width. */
  signed int kind : 10;
  unsigned direct_ready : 2, neutral_output : 1, has_tests : 1;
  /* Array patterns: PATTERN_INDEX when every checked source is an array. */
  unsigned pattern_source : 3;
  /* A read with a type from the flow that another function can undo, and an expression
   * whose value can differ from what the checker says, or only be null besides. See
   * held_types.h. */
  unsigned narrowed : 1, loose : 1, nullable : 1;
  /* An array pattern that only takes items of arrays and texts. */
  unsigned plain_items : 1;
  /* A complete module containing only literal print calls. */
  unsigned literal_print : 1;
  /* The kinds of value that a test before this name rules out. */
  unsigned excluded : 8;
  /* The checker has noted a type for a place that starts here: see flow_root. */
  unsigned place_known : 1;
  /* Synthetic ReferenceError when a with property disappears after lookup. */
  unsigned missing_with_name : 1;
  int flags;
  size_t start, end, text_length;
  size_t name_start; /* Member identifier, unary operand or binary right operand. */
  const char *text;
  double number;
  Node *a, *b, *c, *d, *items, *next, *annotation, *type_parameters;
  /* Non-owning class identity for restricted members and lowered initializers. */
  Node *declaring_class;
  MemberName *member_name;
  Type *type;
  Symbol *symbol;
  Scope *scope;
  Source *source;

  /* Only synthetic import numbers refer to a module. Functions and regexps
   * use the same slot for their emitted function id or module slot. */
  union {
    SourceModule *module_reference;
    uint32_t function_index;
  } target;
};

/* The last two are for an item of an object pattern: whether a record declares it. */
enum { PATTERN_UNKNOWN, PATTERN_INDEX, PATTERN_ITERATE, PATTERN_OWN, PATTERN_OTHER };

Node *source_node(Source *, int, size_t);

typedef struct {
  Node *root, *last;
} PrintProgram;

/* Start with a zeroed program. Append calls from one source in token order. */
void source_append_print(PrintProgram *, Source *, size_t at, const char *, size_t);
Node *source_print_line(Source *, size_t at, const char *, size_t);
Node *source_parse(Source *, int website);
Node *source_parse_unit(Source *, int website, unsigned unit);
void source_reexports(Node *request, Node *exports, int website);
int source_enum_number(Node *, double *);

struct Scope {
  Scope *parent;
  Scope *field_outer; /* Lexical environment outside the lowered constructor. */
  Scope *queries;     /* Value declarations visible only through typeof. */
  Symbol *symbols, **buckets;
  Symbol *arguments; /* The arguments object of OWNER, if its code names it. */
  size_t symbol_count, bucket_count;
  Node *owner;
  int external_module;
  int measured;     /* Whether EFFECTS tells what a call of this function can write. */
  uint64_t effects; /* See checking/flow_effects.h. */
};

/* Erased namespaces coexist with both type and value declarations. */
enum { SYMBOL_NAMESPACE = 2 };

enum {
  SHARED_FUNCTION = 1, /* In a nested function. */
  SHARED_TURNS = 2,    /* In a loop, try or labelled block that it outlives. */
  SHARED_VALUE = 4     /* No assignment: the value itself goes elsewhere. */
};

struct Symbol {
  const char *name;
  Node *declaration;
  Type *type;
  Scope *scope;
  Symbol *next, *alias, *bucket_next;
  Symbol *export_slot; /* The variable for the export table: see forward_live_export. */
  size_t read_early;   /* Where code can first read it, plus one: see first_reads. */
  SourceModule *module, *namespace_module;
  int slot, builtin, is_type, checking, optional, numeric_key;
  int narrowed; /* The checker has noted a type for it or for a part of it. */
  /* Values it can hold, and what a signal in it holds or a function gives.
     See codegen/operand_kinds.h. */
  unsigned kinds, content;
  /* A parameter read only by named members, and the calls that feed it. */
  struct KindRecord *record;
  /* An array that the variable always holds and the program only reads,
     fills with known values or passes to callbacks that cannot reach it. */
  struct KindArray *array;
  int written;            /* The module tree assigns this binding somewhere. */
  int module_object;      /* MODULE_OBJECT_ use, for the object of namespace_module. */
  int accessor;           /* A member of a literal that a function gives or takes. */
  int receiver;           /* Whether it can read `this`, plus one: see interface.c. */
  int shared;             /* SHARED_ bits: where an assignment to it stands, */
  Type *held;             /* What it can hold beside its type. See held_types.h. */
  uint32_t lexical_ready; /* Standalone JS cycles read this before a lexical slot. */
  uint32_t script_initializer; /* Separate from assignment for script let/const. */
  Node *holder;  /* The object that has this variable of a script as a property. */
  Node *judge;   /* The object that only decides whether a script can declare it. */
  int permanent; /* Of a script and not of an eval: nothing can delete it. */
  Node *links;   /* What reads and writes each parameter, for `arguments`. */
};

enum {
  TYPE_ANY = 254,
  TYPE_UNKNOWN = 255,
  TYPE_UNION = 256,
  TYPE_ALIAS,
  TYPE_LITERAL,
  TYPE_ELEMENT,
  TYPE_PROMISE,
  TYPE_BIGINT,
  TYPE_SYMBOL,
  TYPE_NON_PRIMITIVE,
  TYPE_NEVER,
  TYPE_INDEXED /* A dependent T[K] read. element is T and result is K. */
};

struct Type {
  int kind, numeric_view;
  /* Keep each mutable type independent. Group its boolean state so even a
   * primitive need not reserve a separate word for every signature flag. */
  unsigned construct_signature : 1;
  unsigned optional : 1, readonly_array : 1, constructor : 1, callable_constructor : 1,
      abstract_constructor : 1, takes_arguments : 1, implicit_receiver : 1, rest : 1,
      assertion : 1, nonnull_generic : 1, distributive : 1;
  unsigned readonly_string_index : 1, readonly_number_index : 1,
      readonly_symbol_index : 1, intersection_receiver : 1, method_signature : 1,
      written_value : 1; /* A literal from an expression, or a union with one; see
                            frontend_widen. */
  /* Resolved template alternatives below the 100,000 constituent limit. */
  unsigned template_width : 17;
  /* Fixed slots following a tuple rest, also on expanded signatures. */
  uint32_t rest_tail;
  const char *name;
  const char *library_name;
  Type *element, *result, *next;
  Type *symbol_index, *number_index;
  Type *receiver;
  Type *disposal[2];
  Node *syntax;
  Node *conditional; /* Unresolved conditional contributing to this shape. */
  Symbol *properties;
  Type **parameters;
  Type **collection_arguments; // Key and optional value of a built-in collection.
  size_t arity, required;
  uint32_t descriptor_optional_mask; /* Exact bits when re-exporting a binary type. */

  enum { CONSTRAINT_UNCHECKED, CONSTRAINT_ACTIVE, CONSTRAINT_CHECKED } constraint_state;

  Scope *scope;

  Type *predicate;
  size_t predicate_parameter;
  Type *present_element; // Indexed value before Partial adds a missing-key case.
  /* A mapped generic retains the parameter identity and a transformed
   * constraint. Reapply its modifiers once the concrete argument is known. */
  Node *mapped_presence, *mapped_readonly;
};

/* What a program does with iterators; ziran/javascript/iterator is linked for both. */
enum { ITERATORS_KEPT = 1, ITERATOR_METHODS = 2 };

enum ScriptEntry { SCRIPT_DEPENDENCY, SCRIPT_IMPORT, SCRIPT_HANDLER, SCRIPT_TAG };

/* A compiler-requested library is a public package edge, even for a
 * source module without a syntax tree. */
typedef struct LibraryRequest {
  SourceModule *target;
  const char *identity;
  struct LibraryRequest *next;
} LibraryRequest;

typedef struct ModuleImport {
  SourceModule *target;
  int defer;
  int mixed; /* One of the two is JavaScript and the other is not. */
  struct ModuleImport *next;
} ModuleImport;

typedef struct ReceiverImport {
  Node *function, *specifier;
  struct ReceiverImport *next;
} ReceiverImport;

/* The methods that the parents of plain values can have, each kept where live code may
 * reach one: those of Object.prototype, of Function.prototype and of the Boolean,
 * Symbol and BigInt prototypes, and the own properties of the functions Symbol and
 * BigInt. */
enum {
  PROTOTYPE_OBJECT,
  PROTOTYPE_FUNCTION,
  PROTOTYPE_WRAPPER,
  PROTOTYPE_SYMBOL,
  PROTOTYPE_BIG,
  PROTOTYPE_COUNT
};

/* FUNCTION may reach the part PROTOTYPE, or any code when it is UINT32_MAX. */
typedef struct SourcePrototypeDemand {
  uint32_t function;
  int prototype;
  struct SourcePrototypeDemand *next;
} SourcePrototypeDemand;

/* Start code from FIRST up to END that registers methods. */
typedef struct SourceViewDemand {
  uint32_t function, method;
  struct SourceViewDemand *next;
} SourceViewDemand;

typedef struct SourceMethodRange {
  uint32_t first, end;
} SourceMethodRange;

/* Compiler-only ranges: constructing an unused exported value has no effects.
 * The linker keeps demanded ranges in place, preserving initializer order. */
typedef struct SourceInitializer {
  uint32_t function, first, end, slot;
  struct SourceInitializer *next;
  /* With slot UINT32_MAX, this private data is needed only by this body.
   * Several records can name the same range, with any live user keeping it.
   * UINT32_MAX here too marks a range that nothing has asked for yet. */
  uint32_t demanded_function;
  unsigned regexp_parts; /* Or by a program that asks for one of these parts. */
  uint32_t method;       /* Or by one that names this method, counted from 1. */
} SourceInitializer;

/* A resolved import needs its module initialized even without slot reads.
 * With used != NULL, its fresh private record has only literal-key reads;
 * the linker may omit unread loads unless live reflection observes it.
 * This metadata never enters an image. */
typedef struct SourcePrivateRecord {
  uint32_t function, module, object, count;
  uint32_t *arguments, *loads;
  unsigned char *used;
  struct SourcePrivateRecord *next;
} SourcePrivateRecord;

/* Functions of Object that a library has, and the accessor methods of all objects. */
enum {
  OBJECT_ENTRIES = 1,
  OBJECT_SAME = 2,
  OBJECT_OWN = 4,
  OBJECT_ACCESSORS = 8,
  OBJECT_ANY = 15, /* What code that reflects on values may reach. */
  OBJECT_GROUP = 16,
  OBJECT_DESCRIPTORS = 32,
  OBJECT_DEFINE = 64,
  OBJECT_SEAL = 128,
  OBJECT_CLOSED = 256,
  OBJECT_NAMES = 512,
  OBJECT_ALL = 1023,
  OBJECT_NAMED =
      10 /* Shift: named on any value, which a computed key can make Object. */
};

struct SourceModule {
  const struct Language *language;
  SourceInitializer *initializers;
  /* The start code that installs the language's libraries for this module's code. */
  uint32_t libraries_first, libraries_end;
  SourcePrivateRecord *private_records;
  Scope *type_exports;
  Scope *signature_types;
  Source source;
  Node *tree;
  Scope *scope;
  char *path;
  const char *image_origin;
  int index, state;
  uint32_t pending_slots; /* Reserved before dependency registration. */
  unsigned console_members;
  int console_requires_object, console_text_only;
  int writes_marked; /* Operand analysis already marked assignments in this tree. */
  int inlines_math;  /* Calls that are operations, unless Math changes. */
  int changes_math;  /* Math itself is a value here. */
  int awaits;
  int reflects_prototypes;    /* Reflection or a pattern can reach any of them. */
  int escapes_wrappers;       /* Boolean, Symbol, BigInt or Object as a value. */
  int escapes_symbol;         /* The Symbol function as a value. */
  int escapes_big;            /* The BigInt function is used as a value. */
  int escapes_object_statics; /* Object's static methods are read at run time. */
  int escapes_object;         /* Any of them, not only those named. */
  int reads_object_statics;   /* Object.name for a static method. */
  int lists_exports;          /* Its exports are being listed. */
  Node *language_values; /* Gives the built-in values that texts of the module name. */
  int changes_tables;    /* Code may change how one of those adds entries. */
  const Node *called_member; /* The member whose call is being bound. */
  unsigned iterators;        /* ITERATORS_KEPT and ITERATOR_METHODS */
  Node *iterated;            /* The operand whose reader binding just reached. */
  Node *known_table; /* Map or Set as the operand of a use that changes nothing. */
  int needs_atomics_tag;

  /* The one function that the name eval or runScript gives, its variable and what
   * names it. */
  struct ScriptValue {
    uint32_t function, slot;

    struct ScriptUse {
      Node *name;
      struct ScriptUse *next;
    } *uses;
  } evals, scripts;

  int asks_page; /* typeof with window, document or self */

  /* The other names of the page in this module, asked about with typeof or used. */
  struct PageName {
    const char *name;
    int asked, used;
    struct PageName *next;
  } *page_names;

  int changes_regexp;     /* Code may replace a method of RegExp objects. */
  int changes_last_index; /* Code may give lastIndex something else than a count. */
  // Browser scripts publish a callable body. Normal VM initialization only
  // installs that closure, so pages can share imports without starting each other.
  int script, classic, inline_script;
  int dynamic_target, linked_target, deferred, eager;
  int effect_target;   /* A C file that `import "x.c"` runs for its effect. */
  int waits;           /* It awaits at the top level, or imports a module that does. */
  uint32_t start_slot; /* The function that runs a waiting entry, plus one. */
  uint32_t namespace_slot, defer_slot;
  uint32_t object_maker;   /* The function that gives import() this object, plus one. */
  ModuleImport *requested; /* What import() can load for this module. */
  int namespace_used;      /* A program holds the object with the exports. */
  uint32_t evaluating_slot; /* One-based guard for synchronous namespace access. */
  int defer_target, sync_evaluation, has_tla;
  enum ScriptEntry script_entry;
  uint32_t evaluator;
  // Ordered static imports only. Dynamic imports start a separate evaluation.
  ModuleImport *imports;
  unsigned required_libraries[LIBRARY_COUNT];
  LibraryRequest *libraries;
  Node *missing_request;     /* Unresolved static dependency of this graph. */
  const char *link_error;    /* What is wrong there, if it is a SyntaxError. */
  ModuleImport *c99_imports; /* What a C module imports, so what starts before it. */
  ModuleImport *defer_waits; /* Async dependencies started by import.defer(). */
  ReceiverImport *receiver_imports;
  SourceModule *cycle, *stack_next;
  int reads_early; /* Code can read a variable before its declaration. */
  unsigned visit, ancestor;
  uint32_t failure_slot;
  uint32_t
      cycle_task; /* One-based task shared with importers outside an async cycle. */
  void *language_data; /* Private to the language that read this module. */
  int default_view;
  /* This copy of a source file runs only when it is loaded by name or required by
   * such a file. A normal import of the same file has its own module. */
  int file_only;
  void *c99;
  SourceModule *javascript_json;
  SourceModule *javascript_object;
  SourceModule *javascript_console;
  SourceModule *javascript_math; /* Explicit portable standard-library dependency. */
  SourceModule *javascript_reflect;
  SourceModule *javascript_proxy;
  SourceModule *javascript_promise; /* Also gives awaitables their members. */
  SourceModule *await_library;      /* Converts an operand before suspension. */
  SourceModule *javascript_object_statics;
  SourceModule *javascript_array_async;
  SourceModule *javascript_disposable, *javascript_async_disposable;
  SourceModule *javascript_iterator;
  SourceModule *javascript_collections;
  SourceModule *javascript_arguments;
  SourceModule *javascript_tables;
  struct SourceMethodRange *table_fill; /* Start code that registers it. */
  SourceModule *javascript_methods[4];  /* By kind of plain value. */
  /* Start code that supplies a method's function for unusual operands. */
  struct SourceMethodRange *method_ranges;
  /* The parts of the parents that this module's code can reach at all, a bit each, and
   * the start code that asks for them in a library's image. */
  unsigned prototypes;
  struct SourceMethodRange *prototype_ranges;
  SourceModule *javascript_date;
  SourceModule *javascript_regexp;
  SourceModule *javascript_temporal;
  SourceModule *javascript_intl;
  SourceModule *javascript_clone;
  SourceModule *javascript_encoding;
  SourceModule *javascript_predicates;
  SourceModule *javascript_escape;
  SourceModule *javascript_locale;
  SourceModule *javascript_date_locale;
  SourceModule *next;
  uint32_t *line_blocks; /* Source lines at fixed byte intervals during lowering. */

  /* Where a frontend's generated code comes from, by offset in that code. The
     file says which file of the program the origin belongs to. */
  struct SourceAnchor {
    size_t offset, origin;
    const Source *file;
  } *anchors;

  size_t anchor_count;
  int anchored;
};
typedef struct SourceAsset SourceAsset;

struct SourceAsset {
  const char *path;
  uint32_t index;
  int stylesheet, text;
  SourceAsset *next;
};

typedef struct SourceOverlay SourceOverlay;

struct SourceOverlay {
  const char *path;
  char *text;
  size_t length;
  SourceOverlay *next;
};

/* Compiler scratch for a program's append-only sequence of UTF-16 strings.
   The program owns the strings. An index holds only one-based positions.
   A normal compilation owns it for one build. An incremental frontend may
   retain it between chunks, including across collection and pool relocation. */
struct FrontendStringPool {
  uint32_t *slots;
  size_t capacity;
  uint32_t indexed;

  /* During library recording only, remember when lowering first reuses
   * a string that another module had already added to the program. */
  struct LibraryStrings {
    uint32_t before, used, *order, *position;
  } *recording;
};

struct Frontend {
  /* Counts what the flow learns, and when the last turn of a loop or part of a try
   * began. Then the code that ran, latest first, and the reads that rely on what was
   * known before it. See flow_effects.h. */
  uint32_t flow_clock, flow_turn;
  FlowChange *flow_change;
  FlowDoubt *doubts;
  Accessor *accessors;     /* Of every module, */
  uint64_t accessor_names; /* and a bit for each of their names. */
  /* No console call can format %j, so javascript/console links no JSON. */
  int console_without_json;
  int computed_defer; /* A deferred request can name any linked JS module. */
  int loads_dynamic;  /* Only import() leads to the files that it loads now. */
  int module_lines;   /* Error traces also name the lines of C modules. */
  struct PackageBinding *bindings;
  struct PackageSource *package_sources;
  struct ImportCache *import_cache;
  ZxValue package_snapshot;
  struct Website *website;
  SourceOverlay *overlays;
  const char *const *c_defines;
  /* When requested, retain the actual bytes consumed by C preprocessing.
     A search depending on a missing file clears the tracking pointer. */
  SourceOverlay **include_inputs;
  /* Immutable raw C99 header tokens, shared only within this frontend arena. */
  struct C99HeaderTokens *c99_headers;
  struct C99Word *c99_words;
  Arena arena;
  ZxRuntime *runtime;
  const char *compiler_root;
  /* The package around the entry when the entry is one of its published
     libraries, else NULL. */
  const char *package_entry;
  const char *package_root;
  Scope *builtins, *library;
  /* The program can add names to the global object, which bare names then find. */
  int global_names;
  int document_all; /* A program reads document.all, which equals null and undefined. */
  /* Calls with text for a parameter, and calls that compile text of unknown value. */
  struct SourceCall *text_calls, *unknown_sources;
  /* Calls of values that can be an eval, and calls that give one to a parameter. */
  struct SourceCall *eval_calls, *eval_gifts;
  int withs;             /* A `with` statement was bound. */
  size_t with_variables; /* How many with_names.h declared. */
  Scope *defaults;       /* The function whose parameter defaults are being bound. */
  Type *bigint;
  Symbol *jsx_renderer;
  int jsx_components; /* 0 unresolved, 1 elements, -1 direct calls */
  int jsx_resolved;
  struct JsxIgnored *jsx_ignored; /* Properties already warned about. */
  int lua_bridge_scheduled;
  /* The rules for operators on anything but two numbers or two strings, linked
   * after checking when some operand can need them. */
  SourceModule *operand_rules, *operator_rules;
  SourceModule *value_parents, *promise_library; /* They make parents by kind. */
  /* The library of value_parents while no code is known to need it. The linker asks for
   * it, so that a program without such a use never reads it. */
  char *parents_path;
  int only_asked_parents; /* No code of ECMAScript can meet any other. */
  int operator_rules_scheduled;
  int operator_rules_apart; /* The file LIBRARY_START_ID installs them. */
  int atomics_tag_scheduled;
  int late_modules; /* Modules from this one on were linked after the operand kinds. */
  int changes_math; /* The program may replace a function of Math. */
  /* Whether a package can give Python a dictionary, and whether some Python module was
   * read as if none could. The linked program decides, see frontend_gives_maps. */
  int python_maps, python_without_maps;

  /* The kind that each class with a parent in the image's table has, by its shape. */
  struct ClassKind {
    Node *shape;
    uint32_t kind;
    struct ClassKind *next;
  } *class_kinds;

  SourceModule
      *clone_library; /* structuredClone, when a module of the program uses it. */
  /* The module whose foreign_* exports read and write Lua tables for other
   * languages: the Lua library of this program, or else of an imported image. */
  SourceModule *lua_tables;
  struct LanguageState *language_states;
  int exclude_dom; /* Explicit TypeScript library list without DOM. */
  int checking;    /* Only the semantic pass can recover before lowering. */
  struct GenericExpansion *expansions;
  const Node *expanding; /* The deferred application that is being expanded. */
  struct Application **applications; /* Finished uses of generic types. */
  int resolving;                     /* Declarations whose type is being made. */
  struct ClassIndexResolution *class_indexes;
  struct ReturnInference *inferring_returns;
  SourceModule *modules, *tail, *entry;
  unsigned iterators; /* The flags of every module bound so far. */
  /* Kinds of plain value whose prototype or computed method names the code uses. */
  unsigned dynamic_methods;

  /* Reads of a field that the type of a record declares, so no shared method answers.
   */
  struct OwnRead {
    uint32_t function, result;
  } *own_reads;

  size_t own_read_count, own_read_capacity;
  int unusual_arrays; /* A class, a proxy or a species may stand behind an array. */
  int unusual_views;  /* A class may extend a typed array. */
  int names_views;    /* Some module makes typed arrays by name. */
  /* Functions that call a view's method with operands that may need conversion. */
  struct SourceViewDemand *view_demands;
  struct SourcePrototypeDemand *prototype_demands;
  /* The library of RegExp, and the parts of it that lowering asks for. */
  struct SourceModule *regexp;
  unsigned regexp_parts;
  char *entry_dir;
  SourceAsset *assets;
  struct FrontendStringPool *string_pool;
  struct CheckedNumbers *checked_numbers;
  /* Optional parallel byte-set scan. Each output word covers 32 source bytes. */
  void (*mark_source)(const char *, size_t, const char *, uint32_t *);
};

int frontend_forwarded_member(SourceModule *, const char *object, const char *member);
SourceModule *frontend_load_path(Frontend *, const char *path, int runtime);
/* A module that is written as text in another file. PATH only names it. */
SourceModule *frontend_load_text(Frontend *, const char *path, const char *text);
#ifdef ZIRAN_COMPILER_ZX
char *compiler_read_bytes(const char *, size_t *length);
#endif
FILE *frontend_open(Frontend *, const char *path);
char *frontend_read_source(Frontend *, const char *path, size_t *length);

enum { LINK_EXTERNAL_PACKAGES = 1, LINK_MODULE_LINES = 2, LINK_CHECK = 4 };

struct ScriptCache;
void compiler_source_files(ZxRuntime *, const char *, const char *, SourceOverlay *,
                           int, const char **, size_t, const char *const *);
void compiler_source(ZxRuntime *, const char *input, const char *compiler_root,
                     FILE *bindings, SourceOverlay *overlays, int flags,
                     struct ScriptCache *script);
#endif
