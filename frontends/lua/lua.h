#ifndef ZIRAN_LUA_FRONTEND_H
#define ZIRAN_LUA_FRONTEND_H
#include "../../core/frontend.h"

/* Lua 5.1 with the LuaJIT extensions (goto, \x, \z and \u{} escapes, hex
   fractions). Each .lua file becomes one ZX module whose chunk runs as the
   module initializer and whose returned value is its default export. */

enum {
  LUA_TOKEN_END = 256,
  LUA_TOKEN_NAME,
  LUA_TOKEN_NUMBER,
  LUA_TOKEN_STRING,
  LUA_TOKEN_AND,
  LUA_TOKEN_BREAK,
  LUA_TOKEN_DO,
  LUA_TOKEN_ELSE,
  LUA_TOKEN_ELSEIF,
  LUA_TOKEN_END_KEYWORD,
  LUA_TOKEN_FALSE,
  LUA_TOKEN_FOR,
  LUA_TOKEN_FUNCTION,
  LUA_TOKEN_GOTO,
  LUA_TOKEN_IF,
  LUA_TOKEN_IN,
  LUA_TOKEN_LOCAL,
  LUA_TOKEN_NIL,
  LUA_TOKEN_NOT,
  LUA_TOKEN_OR,
  LUA_TOKEN_REPEAT,
  LUA_TOKEN_RETURN,
  LUA_TOKEN_THEN,
  LUA_TOKEN_TRUE,
  LUA_TOKEN_UNTIL,
  LUA_TOKEN_WHILE,
  LUA_TOKEN_CONCAT,
  LUA_TOKEN_DOTS,
  LUA_TOKEN_EQ,
  LUA_TOKEN_GE,
  LUA_TOKEN_LE,
  LUA_TOKEN_NE,
  LUA_TOKEN_LABEL
};

typedef struct {
  int kind;
  size_t start;
  const char *text;
  size_t length;
  double number;
} LuaToken;

typedef struct {
  Source *source;
  size_t at;
  LuaToken token, ahead;
  int has_ahead, binary;
} LuaLexer;

void lua_lex_start(LuaLexer *, Source *);
void lua_lex_next(LuaLexer *);
int lua_lex_peek(LuaLexer *);
const char *lua_token_name(int kind);

typedef struct LuaNode LuaNode;
typedef struct LuaVar LuaVar;
typedef struct LuaUpvalue LuaUpvalue;
typedef struct LuaFunction LuaFunction;
typedef struct LuaRequire LuaRequire;

enum {
  LUA_NIL,
  LUA_TRUE,
  LUA_FALSE,
  LUA_NUMBER,
  LUA_STRING,
  LUA_VARARG,
  LUA_FUNCTION,
  LUA_TABLE,
  LUA_ITEM,
  LUA_PAIR,
  LUA_BINARY,
  LUA_UNARY,
  LUA_AND,
  LUA_OR,
  LUA_LOCAL,
  LUA_UPVALUE,
  LUA_GLOBAL,
  LUA_INDEX,
  LUA_CALL,
  LUA_METHOD,
  LUA_PAREN,
  LUA_REQUIRE,
  LUA_LOCAL_STATEMENT,
  LUA_ASSIGN,
  LUA_CALL_STATEMENT,
  LUA_DO,
  LUA_WHILE,
  LUA_REPEAT,
  LUA_IF,
  LUA_NUMERIC_FOR,
  LUA_GENERIC_FOR,
  LUA_LOCAL_FUNCTION,
  LUA_RETURN,
  LUA_BREAK,
  LUA_GOTO,
  LUA_LABEL
};

/* Binary operators beyond the shared arithmetic and comparison numbers. */
enum { LUA_COMPARE_BASE = 10, LUA_OP_CONCAT = 100 };

enum {
  LUA_SCALAR_NUMBER = 1,
  LUA_SCALAR_STRING,
  LUA_SCALAR_BOOLEAN,
  LUA_SCALAR_NIL,
  LUA_OPTIONAL_NUMBER,
  LUA_OPTIONAL_STRING
};

enum {
  LUA_OS_NOW,
  LUA_OS_DIFFERENCE,
  LUA_OS_TIME,
  LUA_OS_DATE,
  LUA_OS_FIELD,
  LUA_OS_CIVIL,
  LUA_OS_DATE_TYPE,
  LUA_OS_ZONE_DATE,
  LUA_OS_COMPONENT_DATE,
  LUA_OS_LOCAL_DATE_TYPE,
  LUA_OS_COUNT,
  LUA_OS_CLOCK
};

/* a/b/c/d are kind-specific children; list is an owned child list linked
   through next. Index: a=object, b=key. Call: a=callee, list=arguments.
   Method: a=object, text=name, list=arguments. If: a=condition, b=then
   block, c=else part. While/repeat: a=condition, b=block. Numeric for:
   a=start, b=limit, c=step, d=block, vars=variable. Generic for: list=
   expressions, d=block, vars=variables. Local: vars=names, list=values.
   Assign: a=targets, list=values. Block statements are lists in a. */
struct LuaNode {
  int kind, op;
  int scalar_kind;   /* Ignored unless the whole private-chunk proof succeeds. */
  int scalar_known;  /* number holds the value proven in source order. */
  int scalar_digits; /* Upper bound on integer digits, excluding negative zero. */
  int scalar_length_known;
  size_t scalar_length; /* Lua byte length, independent of neutral text units. */
  size_t start;
  const char *text;
  size_t length;
  double number;
  LuaNode *a, *b, *c, *d, *list, *next;
  LuaVar *var, *vars;
  LuaFunction *function;
  int upvalue;
  SourceModule *module;
};

/* Lua's %.14g uses plain exact digits for integers strictly inside this range.
 * The range test precedes conversion, excluding infinities and NaNs too. */
static inline int lua_scalar_integer(const LuaNode *node) {
  return node->scalar_kind == LUA_SCALAR_NUMBER && node->scalar_known &&
         node->number > -1e14 && node->number < 1e14 &&
         node->number == (double)(int64_t)node->number;
}

struct LuaVar {
  const char *name;
  LuaFunction *function;
  int captured;
  uint32_t slot;
  LuaVar *scope_next, *next;
};

struct LuaUpvalue {
  LuaVar *var;
  int from_parent_local, parent_index;
  LuaUpvalue *next;
};

struct LuaFunction {
  LuaFunction *parent;
  LuaVar *params;
  int nparams, vararg, uses_globals;
  LuaNode *body;
  LuaUpvalue *upvalues;
  int nupvalues;
  const char *name;
  size_t start, body_start, end;
};

#define LUA_DUMP_MAGIC "\033ZXL2"
#define LUA_DUMP_KEY "@lua.dump"
char *lua_dump_tokens(Source *, LuaFunction *, size_t *);

struct LuaRequire {
  const char *name;
  SourceModule *module;
  LuaRequire *next;
};

typedef SourceModule *(*LuaResolve)(Frontend *, SourceModule *, const char *);

enum { LUA_REQUIRE_LIMIT = 16, LUA_LOADER_LIMIT = 4 };

typedef struct {
  const char *name, *open, *run, *method_range, *channel_map, *check_range;
  const char *call_range, *check_rows, *record_range, *array_range, *dense_table,
      *count_rows;
  /* Every reference to the name, including resolved build-time requires. */
  size_t references;
  /* The ziran/lua exports a host module's native code reads by name, as
     "family:export" (base:rawset, lua:concat), from its native.json. */
  const char *
    requires[
        LUA_REQUIRE_LIMIT];
  size_t require_count;
  /* The host module's functions that load a Lua file of the project by name,
     as the last fields of an access: "filesystem.load". */
  const char *loaders[LUA_LOADER_LIMIT];
  size_t loader_count;
} LuaGlobal;

/* Slots of the ziran/lua semantics module. Every Lua operation lowers to a
   call into one of these entries; the module is a plain C99 compatibility
   module reached through shared ZX instructions. */
typedef enum {
  LUA_LIB_INDEX,
  LUA_LIB_SET_INDEX,
  LUA_LIB_ARITH,
  LUA_LIB_UNARY,
  LUA_LIB_COMPARE,
  LUA_LIB_TEST,
  LUA_LIB_LITERAL,
  LUA_LIB_SELECT,
  LUA_LIB_CALL,
  LUA_LIB_CALL_KEEP,
  LUA_LIB_TAIL,
  LUA_LIB_METHOD,
  LUA_LIB_METHOD_KEEP,
  LUA_LIB_METHOD_TAIL,
  LUA_LIB_TABLE,
  LUA_LIB_VALUES,
  LUA_LIB_CONCAT,
  LUA_LIB_FOR_NUMBER,
  /* Calls and returns with at most three single values pass them as
     parameters instead of building an argument list. */
  LUA_LIB_CALL_FIXED,
  LUA_LIB_METHOD_FIXED,
  LUA_LIB_VALUES_FIXED,
  LUA_LIB_PACK,
  LUA_LIB_ASCII_FIELD,
  LUA_LIB_RESULT,
  LUA_LIB_TAIL_FIXED,
  LUA_LIB_ASCII_STORE,
  LUA_LIB_LENGTH,
  LUA_LIB_RECORD,
  LUA_LIB_METHOD_FOUND,
  LUA_LIB_TAIL_LIBRARY,
  LUA_LIB_LOOP_NEXT,
  LUA_LIB_LOOP_VALUE,
  LUA_LIB_CALL_MANY,
  LUA_LIB_CHUNK_ADD,
  LUA_LIB_CHUNK_REQUIRE,
  LUA_LIB_COUNT
} LuaEntry;

/* The ziran/lua module's export names, indexed by LuaEntry. Both the
   compile-time loader and the runtime chunk compiler resolve entries
   against this list. */
#define LUA_LIBRARY_ENTRIES                                                            \
  {"index",        "set_index",  "arith",       "unary",        "compare",             \
   "test",         "literal",    "select",      "call",         "call_keep",           \
   "tail",         "method",     "method_keep", "method_tail",  "table",               \
   "values",       "concat",     "for_number",  "call_fixed",   "method_fixed",        \
   "values_fixed", "pack",       "ascii_field", "result",       "tail_fixed",          \
   "ascii_store",  "length",     "record",      "method_found", "tail_library",        \
   "loop_next",    "loop_value", "call_many",   "chunk_add",    "chunk_require"}

/* Standard library families outside the semantics module, each its own
   ziran/lua source with an "open" export. A module links a family only
   when it can reach it (see modules.c). */
typedef enum {
  LUA_FAMILY_BASE,
  LUA_FAMILY_BIT,
  LUA_FAMILY_IO,
  LUA_FAMILY_OS,
  LUA_FAMILY_STRING,
  LUA_FAMILY_TABLE,
  LUA_FAMILY_PACKAGE,
  LUA_FAMILY_COROUTINE,
  LUA_FAMILY_DEBUG,
  LUA_FAMILY_JIT,
  LUA_FAMILY_COUNT
} LuaFamily;

enum { LUA_BASE_LIMIT = 32 };

typedef struct {
  LuaFunction *chunk;
  LuaRequire *dependencies;
  LuaGlobal *globals;
  size_t global_count, global_capacity;
  /* The implicit ziran/lua import and the slots of its entries. The math
     facility binding is resolved with the entries by the build-time loader;
     runtime chunks read the image export table instead. */
  SourceModule *library;
  Symbol *entries[LUA_LIB_COUNT];
  Symbol *facility, *math_guard;
  Symbol *bootstrap;
  /* The base functions this chunk installs into the globals: every one
     when it can reach globals by a computed name, otherwise those it names
     and the ones they call through the globals (print: tostring). */
  Symbol *install;
  Symbol *installs[LUA_BASE_LIMIT];
  const char *install_names[LUA_BASE_LIMIT];
  size_t install_count;
  /* Exports kept for host modules that read them by name: each chunk that
     names such a module reads their slots, so the linker keeps them. */
  SourceModule *kept_modules[LUA_BASE_LIMIT];
  Symbol *kept[LUA_BASE_LIMIT];
  size_t kept_count;
  int dumpable;
  int closed_environment, needs_string, needs_math, indexes;
  int fixed_globals; /* Private root may narrow literal _G fields. */
  int scalar_output, numeric_locals;
  Symbol *scalar_os[LUA_OS_COUNT];
  SourceModule *number_format;
  Symbol *number_text;
  int loadable; /* The program can load this file by name while it runs. */
  /* The linked standard library families and their open exports. Runtime
     chunks link none: the program that loads them already opened all. */
  SourceModule *families[LUA_FAMILY_COUNT];
  Symbol *debug_event, *jit_step;
  Symbol *family_opens[LUA_FAMILY_COUNT];
  Symbol *family_install[LUA_FAMILY_COUNT];
  Symbol *family_members[LUA_FAMILY_COUNT][LUA_BASE_LIMIT];
  const char *family_names[LUA_FAMILY_COUNT][LUA_BASE_LIMIT];
  size_t family_count[LUA_FAMILY_COUNT];
} LuaModule;

LuaModule *lua_parse_file(Frontend *, SourceModule *);
LuaModule *lua_parse(Frontend *, SourceModule *, LuaResolve);
void lua_lower(Frontend *, SourceModule *, int runtime_chunk);
#endif
