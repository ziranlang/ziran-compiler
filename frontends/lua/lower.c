#include "lua.h"
#include "../../../../modules/lua/date_components.h"
#include "../../codegen/emit.h"
#include "operations.h"
#include "../../../zx/opcodes.h"
#include "../../../zx/ops01.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Lua module globals: slot 0 holds the chunk's returned value (the default
   export) and slot 1 the global environment table. */
enum { MODULE_RESULT, MODULE_ENVIRONMENT, MODULE_SLOTS };

/* ZX binary operation numbers used for numeric for loops. */
enum {
  BINARY_ADD = 0,
  BINARY_LESS_EQUAL = 9,
  BINARY_GREATER = 10,
  BINARY_GREATER_EQUAL = 11
};

typedef struct {
  uint32_t *data;
  size_t count, capacity;
  uint32_t small[8];
} Words;

typedef struct Loop Loop;

struct Loop {
  Loop *parent;
  Words breaks;
  LuaVar *number;
};

typedef struct Label Label;

struct Label {
  const char *name;
  int block;
  uint32_t at;
  size_t start;
  Label *next;
};

typedef struct {
  int parent;
} Block;

typedef struct Emit Emit;

struct Emit {
  CodeBuffer code;
  Arena *scratch;
  Frontend *frontend;
  SourceModule *module;
  LuaFunction *source;
  uint32_t index, registers, locals, environment, varargs;
  uint32_t peak, cell_end;
  int is_chunk, runtime_chunk;
  Loop *loop;
  Label *labels, *gotos;
  Block *scopes;
  int block, blocks, block_capacity;
  /* Debug metadata: [first, last, capture-name...] words for the function
     itself and the entry scope's [line, position, name, slot-flag...] pairs
     for every declared local, parameters first. */
  Words debug_info, debug_locals;
  /* Source line table: byte offsets just after each newline. */
  const size_t *lines;
  size_t line_count;
  uint32_t line;
};

static void lower_block(Emit *, LuaNode *);
static uint32_t expression(Emit *, LuaNode *);
static uint32_t entry(Emit *, int);

static void *resize(void *p, size_t count, size_t size) {
  p = realloc(p, (count ? count : 1) * size);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

static void *scratch_array(Emit *e, const void *data, size_t used, size_t capacity,
                           size_t size) {
  if (capacity < used || capacity > SIZE_MAX / size) {
    zx_error("Lua compiler buffer overflow");
  }
  void *next = source_alloc(e->scratch, capacity * size);
  if (used) {
    memcpy(next, data, used * size);
  }
  return next;
}

static void push(Emit *e, Words *w, uint32_t value) {
  if (!w->capacity) {
    w->data = w->small;
    w->capacity = sizeof w->small / sizeof *w->small;
  } else if (w->count == w->capacity) {
    w->capacity *= 2;
    w->data = scratch_array(e, w->data, w->count, w->capacity, sizeof *w->data);
  }
  w->data[w->count++] = value;
}

static ZxFunction *output(Emit *e) {
  return &e->frontend->runtime->program.functions[e->index];
}

static void debug_event(Emit *e, double code);

static uint32_t emit_words(Emit *e, uint32_t op, const uint32_t *args, size_t count) {
  if (op == ZX_OP_RETURN && !e->is_chunk && e->source) {
    debug_event(e, -1);
  }
  return append_instruction(&e->code, output(e), op, args, count, 0, 0);
}

#define EMIT(e, op, ...)                                                               \
  emit_words(e, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                 \
             sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t temporary(Emit *e, uint32_t op, const uint32_t *args, size_t count) {
  uint32_t reg = e->registers++;
  append_instruction(&e->code, output(e), op, args, count, 1, reg);
  return reg;
}

#define TEMP(e, op, ...)                                                               \
  temporary(e, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                  \
            sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t here(Emit *e) {
  return output(e)->length;
}

static void patch(Emit *e, uint32_t instruction, uint32_t operand, uint32_t target) {
  output(e)->code[instruction].args[operand] = target;
}

static uint32_t jump(Emit *e) {
  return EMIT(e, JUMP, 0);
}

static void move(Emit *e, uint32_t target, uint32_t value) {
  EMIT(e, MOVE, target, value);
}

static uint32_t fresh(Emit *e) {
  return e->registers++;
}

static uint32_t nil(Emit *e) {
  return temporary(e, ZX_OP_UNDEFINED, NULL, 0);
}

static uint32_t number(Emit *e, double value) {
  uint32_t words[2];
  number_words(value, words);
  return TEMP(e, NUMBER, words[0], words[1]);
}

static uint32_t string_index(Emit *e, const char *text, size_t length, int *ascii) {
  uint16_t *units = resize(NULL, length, sizeof *units);
  *ascii = 1;
  for (size_t i = 0; i < length; i++) {
    units[i] = (unsigned char)text[i];
    if (units[i] >= 0x80) {
      *ascii = 0;
    }
  }
  uint32_t index = frontend_units(e->frontend, units, length);
  free(units);
  return index;
}

/* The hash of an ASCII text key in the module's table storage (lua_key_hash). */
static uint32_t text_hash(const char *text, size_t length) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < length; i++) {
    hash = (hash ^ (unsigned char)text[i]) * 16777619u;
  }
  return hash;
}

static uint32_t string(Emit *e, const char *text, size_t length) {
  if (((LuaModule *)e->module->lua)->scalar_output) {
    /* The whole-root proof excludes byte operations and validates every
     * literal. Decode with the shared frontend path, preserving NULs and
     * supplementary characters rather than treating UTF-8 bytes as units. */
    return TEMP(e, STRING, frontend_string(e->frontend, text, length));
  }
  int ascii;
  uint32_t index = string_index(e, text, length, &ascii);
  uint32_t value = TEMP(e, STRING, index);
  /* Non-ASCII text needs the Lua byte string now; plain text converts when
     a module entry first needs its bytes. A long text is data, not a name:
     convert it once here instead of in every operation on it. */
  return ascii && length <= 64 ? value
                               : TEMP(e, CALL, entry(e, LUA_LIB_LITERAL), value);
}

/* The source line of a byte offset, 1-based. */
static uint32_t source_line(Emit *e, size_t offset) {
  size_t low = 0, high = e->line_count;
  while (high - low > 1) {
    size_t middle = (low + high) / 2;
    if (e->lines[middle] <= offset) {
      low = middle;
    } else {
      high = middle;
    }
  }
  return (uint32_t)(low + 1);
}

/* Reserve scratch registers only for the event call. Statement lowering
 * depends on new locals starting at the original register frontier. */
static void debug_event(Emit *e, double code) {
  LuaModule *lua = e->module->lua;
  SourceModule *debug = lua->families[LUA_FAMILY_DEBUG];
  if (!debug) {
    return;
  }
  Symbol *event = lua->debug_event;
  uint32_t mark = e->registers;
  uint32_t callback =
      TEMP(e, GLOBAL_GET, (uint32_t)debug->index, (uint32_t)event->slot);
  TEMP(e, CALL, callback, number(e, code));
  if (e->registers > e->peak) {
    e->peak = e->registers;
  }
  e->registers = mark;
}

/* Chunk frames report the line of the statement they run. Emit a LINE
   record when the position changes; the interpreter stores it on the frame
   for error positions and for the debug library. Loop headers emit before
   the backedge target so every iteration refreshes the line. */
static void mark_line(Emit *e, size_t offset) {
  uint32_t line = source_line(e, offset);
  if (line != e->line) {
    e->line = line;
    EMIT(e, LINE, line);
    debug_event(e, line);
  }
}

static uint32_t name_index(Emit *e, const char *text) {
  int ascii;
  return string_index(e, text, strlen(text), &ascii);
}

static _Noreturn void error_at(Emit *e, size_t start, const char *message,
                               const char *detail) {
  source_error(&e->module->source, start, message, detail);
}

/* Blocks and labels */

static void enter_block(Emit *e) {
  if (e->blocks == e->block_capacity) {
    if (e->block_capacity > INT_MAX / 2) {
      zx_error("too many Lua blocks");
    }
    e->block_capacity = e->block_capacity ? e->block_capacity * 2 : 16;
    e->scopes =
        scratch_array(e, e->scopes, e->blocks, e->block_capacity, sizeof *e->scopes);
  }
  e->scopes[e->blocks] = (Block){e->block};
  e->block = e->blocks++;
}

static void leave_block(Emit *e) {
  e->block = e->scopes[e->block].parent;
}

static int block_visible(Emit *e, int label_block, int from) {
  for (int block = from; block >= 0; block = e->scopes[block].parent) {
    if (block == label_block) {
      return 1;
    }
  }
  return 0;
}

static void resolve_gotos(Emit *e) {
  for (Label *g = e->gotos; g; g = g->next) {
    Label *target = NULL;
    for (Label *l = e->labels; l; l = l->next) {
      if (!strcmp(l->name, g->name) && block_visible(e, l->block, g->block)) {
        target = l;
        break;
      }
    }
    if (!target) {
      error_at(e, g->start, "no visible label '%s' for goto", g->name);
    }
    patch(e, g->at, 0, target->at);
  }
}

/* Variables */

/* Records a declared local for the function's debug scope: its source name
   and its (slot << 1) | captured encoding, exactly what the runtime's debug
   library resolves against frame locals and registers. */
static void debug_local(Emit *e, LuaVar *var) {
  push(e, &e->debug_locals, name_index(e, var->name));
  push(e, &e->debug_locals, (var->slot << 1) | (unsigned)var->captured);
}

/* The function's debug info record: [first, last, capture-name...] string
   ids, written before any instruction lowers. */
static void function_debug_info(Emit *e) {
  push(e, &e->debug_info, e->is_chunk ? 0 : source_line(e, e->source->start));
  push(e, &e->debug_info, e->is_chunk ? 0 : source_line(e, e->source->end));
  for (LuaUpvalue *upvalue = e->source->upvalues; upvalue; upvalue = upvalue->next) {
    push(e, &e->debug_info, name_index(e, upvalue->var->name));
  }
}

static void declare(Emit *e, LuaVar *var, uint32_t value) {
  if (var->captured) {
    var->slot = e->locals++;
    EMIT(e, LOCAL_NEW, var->slot, value);
  } else {
    var->slot = fresh(e);
    move(e, var->slot, value);
  }
  debug_local(e, var);
}

/* The environment table rides in the closure's last capture as a cell, so
   setfenv writes through it and every sharer sees the change immediately. */
static uint32_t environment_capture(Emit *e) {
  return e->is_chunk ? 0 : (uint32_t)e->source->nupvalues;
}

static uint32_t environment(Emit *e) {
  return TEMP(e, CAPTURE_GET, environment_capture(e));
}

/* Expressions */

static int is_multiple(LuaNode *n) {
  return n && (n->kind == LUA_CALL || n->kind == LUA_METHOD || n->kind == LUA_VARARG);
}

/* "local 'x'", "global 'f'", "field 'k'" or "upvalue 'u'" for error
   messages about the value of N, as a string index; UINT32_MAX for none. */
static uint32_t describe(Emit *e, LuaNode *n) {
  const char *kind = NULL, *name = NULL;
  switch (n->kind) {
  case LUA_LOCAL:
    kind = "local";
    name = n->var->name;
    break;
  case LUA_UPVALUE:
    kind = "upvalue";
    name = n->var->name;
    break;
  case LUA_GLOBAL:
    kind = "global";
    name = n->text;
    break;
  case LUA_INDEX:
    /* As Lua 5.1 names a table read: its constant string key, else '?'. */
    kind = "field";
    name = n->b->kind == LUA_STRING ? n->b->text : "?";
    break;
  case LUA_METHOD:
    kind = "method";
    name = n->text;
    break;
  case LUA_PAREN:
    /* Parentheses keep the name, as in Lua's bytecode. */
    return describe(e, n->a);
  default:
    break;
  }
  if (!kind) {
    return UINT32_MAX;
  }
  size_t length = strlen(kind) + strlen(name) + 4;
  char *text = resize(NULL, length, 1);
  snprintf(text, length, "%s '%s'", kind, name);
  uint32_t index = name_index(e, text);
  free(text);
  return index;
}

/* The slot of a ziran/lua module entry, as a value for CALL. */
static uint32_t entry(Emit *e, int which) {
  LuaModule *lua = e->module->lua;
  return TEMP(e, GLOBAL_GET, (uint32_t)lua->library->index,
              (uint32_t)lua->entries[which]->slot);
}

/* The slot of the math facility export, as a value for CALL. The name stays
   frontend-owned: compiled chunks bind it from the parse-time module scope,
   and a runtime chunk reads the image's export table — the generic imported
   module handling — so no loader hardcodes library export names. */
static uint32_t named_entry(Emit *e) {
  LuaModule *lua = e->module->lua;
  if (e->runtime_chunk) {
    ZxRuntime *r = e->frontend->runtime;
    ZxModule *module = &r->program.modules[lua->library->index];
    for (uint32_t j = 0; j < module->export_count; j++) {
      char *name = zx_to_utf8(r, r->program.strings[module->exports[j].name]);
      uint32_t slot = module->exports[j].slot;
      int hit = !strcmp(name, "math_open");
      free(name);
      if (hit) {
        return TEMP(e, GLOBAL_GET, (uint32_t)lua->library->index, slot);
      }
    }
    zx_error("load requires the ziran/lua math facility export in the image");
  }
  return TEMP(e, GLOBAL_GET, (uint32_t)lua->library->index,
              (uint32_t)lua->facility->slot);
}

/* Error-message operand names travel as text values; none means the
   module reports the value without a name. */
static uint32_t name_value(Emit *e, LuaNode *n) {
  uint32_t index = describe(e, n);
  return index == UINT32_MAX ? nil(e) : TEMP(e, STRING, index);
}

static uint32_t compare_numbers(Emit *e, int op, uint32_t a, uint32_t b);
static uint32_t literal_read(Emit *e, uint32_t object, LuaNode *key, uint32_t name);

/* Tells whether a value is a Lua function: a closure declared to return a
   result pack. */
static uint32_t lua_function_test(Emit *e, uint32_t value) {
  uint32_t query = TEMP(e, BUILTIN, ZX_BUILTIN_RESULT_TYPE);
  uint32_t declared = TEMP(e, CALL, query, value);
  return compare_numbers(e, ZX_LUA_EQ, declared, number(e, ZX_RESULT_PACK));
}

/* The call through the ziran/lua module, for any callee. */
static uint32_t module_call(Emit *e, LuaNode *n, int keep, int expands, uint32_t callee,
                            uint32_t object, int found, const Words *list) {
  if (found) {
    uint32_t operands[8];
    operands[1] = number(e, (double)((keep ? 4 : 0) + list->count));
    operands[2] = object;
    operands[3] = string(e, n->text, n->length);
    operands[4] = callee;
    uint32_t none = list->count < 3 ? nil(e) : 0;
    for (size_t i = 0; i < 3; i++) {
      operands[5 + i] = i < list->count ? list->data[i] : none;
    }
    operands[0] = entry(e, LUA_LIB_METHOD_FOUND);
    return temporary(e, ZX_OP_CALL, operands, 8);
  }
  /* Up to three single-value arguments go to the fixed entry as parameters,
     with the result policy (0 first, 1 all) times four plus the count and
     nil in the unused ones. The entry is read last, just before the call. */
  int fixed = n->kind == LUA_METHOD ? LUA_LIB_METHOD_FIXED : LUA_LIB_CALL_FIXED;
  if (!expands && list->count <= 3) {
    uint32_t operands[7];
    operands[1] = number(e, (double)((keep ? 4 : 0) + list->count));
    if (n->kind == LUA_METHOD) {
      operands[2] = object;
      operands[3] = string(e, n->text, n->length);
    } else {
      operands[2] = callee;
      operands[3] = name_value(e, n->a);
    }
    uint32_t none = list->count < 3 ? nil(e) : 0;
    for (size_t i = 0; i < 3; i++) {
      operands[4 + i] = i < list->count ? list->data[i] : none;
    }
    operands[0] = entry(e, fixed);
    return temporary(e, ZX_OP_CALL, operands, 7);
  }
  if (!expands && n->kind != LUA_METHOD && list->count <= 8) {
    uint32_t operands[12];
    operands[1] = number(e, (double)((keep ? 16 : 0) + list->count));
    operands[2] = callee;
    operands[3] = name_value(e, n->a);
    uint32_t none = list->count < 8 ? nil(e) : 0;
    for (size_t i = 0; i < 8; i++) {
      operands[4 + i] = i < list->count ? list->data[i] : none;
    }
    operands[0] = entry(e, LUA_LIB_CALL_MANY);
    return temporary(e, ZX_OP_CALL, operands, 12);
  }
  Words all = {0};
  push(e, &all,
       entry(e, keep ? (n->kind == LUA_METHOD ? LUA_LIB_METHOD_KEEP : LUA_LIB_CALL_KEEP)
                     : (n->kind == LUA_METHOD ? LUA_LIB_METHOD : LUA_LIB_CALL)));
  if (n->kind == LUA_METHOD) {
    push(e, &all, object);
    push(e, &all, string(e, n->text, n->length));
  } else {
    push(e, &all, callee);
    push(e, &all, name_value(e, n->a));
  }
  for (size_t i = 0; i < list->count; i++) {
    push(e, &all, list->data[i]);
  }
  return temporary(e, ZX_OP_CALL, all.data, all.count);
}

static const LuaNode *last_argument(const LuaNode *n) {
  const LuaNode *last = n->list;
  while (last && last->next) {
    last = last->next;
  }
  return last;
}

static uint32_t scalar_os_entry(Emit *e, int op) {
  LuaModule *lua = e->module->lua;
  return TEMP(e, GLOBAL_GET, (uint32_t)lua->families[LUA_FAMILY_OS]->index,
              (uint32_t)lua->scalar_os[op]->slot);
}

static void require_scalar_number(Emit *e, LuaNode *operand, uint32_t value,
                                  int indexing) {
  uint32_t missing =
      TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), value, nil(e));
  uint32_t present = EMIT(e, BRANCH, missing, 0);
  /* The initializer has no Lua environment frame for lua_where to inspect.
   * Its source, line and only possible failed operand are known here. */
  const char *path = e->module->path;
  const char *file = strrchr(path, '/');
  file = file ? file + 1 : path;
  size_t length = strlen(file);
  while (operand->kind == LUA_PAREN) {
    operand = operand->a;
  }
  char what[224] = "a nil value";
  if (operand->kind == LUA_LOCAL) {
    char name[200];
    snprintf(name, sizeof name, "local '%s'", operand->var->name);
    snprintf(what, sizeof what, "%s (a nil value)", name);
  }
  char message[384];
  snprintf(message, sizeof message, "%s%s:%u: attempt to %s %s",
           length >= 60 ? "..." : "", length >= 60 ? file + length - 56 : file, e->line,
           indexing ? "index" : "perform arithmetic on", what);
  EMIT(e, THROW, string(e, message, strlen(message)));
  patch(e, present, 1, here(e));
}

/* A failed calendar conversion yields nil. Test the result before formatting
 * so that an empty string or a timestamp of zero keeps its actual type. */
static uint32_t optional_text(Emit *e, int kind, uint32_t value, int type) {
  LuaModule *lua = e->module->lua;
  uint32_t result = fresh(e);
  uint32_t missing =
      TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), value, nil(e));
  uint32_t present = EMIT(e, BRANCH, missing, 0);
  move(e, result, string(e, "nil", 3));
  uint32_t done = jump(e);
  patch(e, present, 1, here(e));
  if (type) {
    value = string(e, kind == LUA_OPTIONAL_NUMBER ? "number" : "string", 6);
  } else if (kind == LUA_OPTIONAL_NUMBER) {
    uint32_t format = TEMP(e, GLOBAL_GET, (uint32_t)lua->number_format->index,
                           (uint32_t)lua->number_text->slot);
    value = TEMP(e, CALL, format, value);
  }
  move(e, result, value);
  patch(e, done, 0, here(e));
  return result;
}

static size_t integer_text(char *out, size_t capacity, double value) {
  int length = snprintf(out, capacity, "%.0f", value);
  if (length < 0 || (size_t)length >= capacity) {
    zx_error("invalid constant integer text");
  }
  return (size_t)length;
}

static uint32_t scalar_text(Emit *e, LuaNode *node, uint32_t value) {
  if (node->scalar_kind == LUA_OPTIONAL_NUMBER ||
      node->scalar_kind == LUA_OPTIONAL_STRING) {
    return optional_text(e, node->scalar_kind, value, 0);
  }
  if (node->scalar_kind == LUA_SCALAR_BOOLEAN) {
    if (node->scalar_known) {
      return node->number ? string(e, "true", 4) : string(e, "false", 5);
    }
    uint32_t result = fresh(e);
    uint32_t no = EMIT(e, BRANCH, value, 0);
    move(e, result, string(e, "true", 4));
    uint32_t done = jump(e);
    patch(e, no, 1, here(e));
    move(e, result, string(e, "false", 5));
    patch(e, done, 0, here(e));
    return result;
  }
  if (node->scalar_kind == LUA_SCALAR_NIL) {
    return string(e, "nil", 3);
  }
  if (node->scalar_kind == LUA_SCALAR_NUMBER) {
    /* The proven integer fits the plain-digit range of Lua %.14g. */
    if (node->scalar_digits) {
      return TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_STRING), value);
    }
    if (lua_scalar_integer(node)) {
      char text[32];
      size_t length = integer_text(text, sizeof text, node->number);
      return string(e, text, length);
    }
    LuaModule *lua = e->module->lua;
    uint32_t format = TEMP(e, GLOBAL_GET, (uint32_t)lua->number_format->index,
                           (uint32_t)lua->number_text->slot);
    return TEMP(e, CALL, format, value);
  }
  return value;
}

/* Only an explicit constant UTC timestamp is independent of the host. Stay
 * in the exact integer range of the scalar proof. Dynamic and unrepresentable
 * dates retain the module's normal conversion and nil diagnostics. */
static int constant_utc(LuaNode *format, OsCivil *civil, int field) {
  if (!format || !format->length || format->text[0] != '!' || !format->next ||
      !lua_scalar_integer(format->next)) {
    return 0;
  }
  double days = os_utc_fields(format->next->number, civil);
  civil->weekday = ziran_days_weekday(days);
  if (field == 7) {
    civil->yearday = (int)(days - ziran_days_from_civil(civil->year, 1, 1.0));
  }
  return 1;
}

/* Preserve timestamp evaluation even when all rendered bytes are known. */
static size_t constant_date_text(Emit *e, LuaNode *n, char *out) {
  OsCivil civil;
  if (n->kind != LUA_CALL || n->op != LUA_OS_COMPONENT_DATE ||
      n->list->length > OS_COMPONENT_LIMIT || !constant_utc(n->list, &civil, -1)) {
    return SIZE_MAX;
  }
  size_t length =
      os_render_components(out, n->list->text + 1, n->list->length - 1, &civil);
  if (length != SIZE_MAX) {
    expression(e, n->list->next);
  }
  return length;
}

/* A private scalar print cannot invoke tostring hooks. Batch adjacent known
 * bytes, including separators, while evaluating arguments in source order. */
static uint32_t scalar_print(Emit *e, LuaNode *args) {
  uint32_t text = UINT32_MAX;
  size_t used = 0, capacity = 0;
  char *pending = NULL;
  for (LuaNode *arg = args; arg; arg = arg->next) {
    char buffer[OS_COMPONENT_BYTES];
    const char *bytes = buffer;
    size_t length = constant_date_text(e, arg, buffer);
    if (arg->kind == LUA_STRING) {
      bytes = arg->text;
      length = arg->length;
    } else if (lua_scalar_integer(arg)) {
      expression(e, arg);
      length = integer_text(buffer, sizeof buffer, arg->number);
    } else if (arg->kind == LUA_INDEX) {
      OsCivil civil;
      if (constant_utc(arg->a->list, &civil, arg->op)) {
        expression(e, arg->a->list->next);
        length = integer_text(buffer, sizeof buffer, os_civil_field(&civil, arg->op));
      }
    }
    size_t count = length == SIZE_MAX ? 0 : length;
    if (count >= SIZE_MAX - used) {
      zx_error("Lua print text too long");
    }
    size_t need = used + count + 1;
    if (need > capacity) {
      capacity = need > SIZE_MAX / 2 ? need : need * 2;
      pending = scratch_array(e, pending, used, capacity, 1);
    }
    if (arg != args) {
      pending[used++] = '\t';
    }
    if (count) {
      memcpy(pending + used, bytes, count);
      used += count;
    }
    if (length == SIZE_MAX || !arg->next) {
      if (used) {
        uint32_t part = string(e, pending, used);
        text = text == UINT32_MAX ? part : TEMP(e, ARITH, BINARY_ADD, text, part);
        used = 0;
      }
      if (length == SIZE_MAX) {
        uint32_t part = scalar_text(e, arg, expression(e, arg));
        text = text == UINT32_MAX ? part : TEMP(e, ARITH, BINARY_ADD, text, part);
      }
    }
  }
  if (text == UINT32_MAX) {
    text = string(e, "", 0);
  }
  TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_PRINT), text);
  return nil(e);
}

/* Lowers a call as a ziran/lua module entry call. The plain entries hand
   back the call's first result and the keep entries its whole pack; the
   module expands a trailing pack argument, so multi-value adjustments stay
   exact. */
/* Only a library function installed by this image can use its raw table
 * adapter. Both the callee and the argument have already been evaluated.
 * Preserve normal calls for overrides, extra results and debug hooks. */
static uint32_t dense_call(Emit *e, LuaNode *n, uint32_t callee, const Words *args,
                           int keep, uint32_t result, int tail) {
  LuaModule *lua = e->module->lua;
  if (n->kind != LUA_CALL || n->a->kind != LUA_INDEX || n->a->b->kind != LUA_STRING ||
      args->count != 1 || e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return UINT32_MAX;
  }
  LuaNode *key = n->a->b;
  int sort = !keep && key->length == 4 && !memcmp(key->text, "sort", 4);
  if (!sort && (key->length != 6 || memcmp(key->text, "concat", 6))) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].dense_table;
  }
  size_t family = LUA_FAMILY_TABLE;
  const char *name = sort ? "sort" : "concat";
  Symbol *member = NULL;
  for (size_t i = 0; i < lua->family_count[family]; i++) {
    if (!strcmp(lua->family_names[family][i], name)) {
      member = lua->family_members[family][i];
      break;
    }
  }
  if (!provider || !member) {
    return UINT32_MAX;
  }
  uint32_t expected = TEMP(e, GLOBAL_GET, (uint32_t)lua->families[family]->index,
                           (uint32_t)member->slot);
  uint32_t same =
      TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), callee, expected);
  uint32_t other =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_EQ, same, number(e, 1)), 0);
  uint32_t answer = TEMP(e, CALL, TEMP(e, NATIVE, name_index(e, provider)),
                         string(e, name, key->length), args->data[0]);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), answer);
  uint32_t miss =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_NE, tag, number(e, ZX_VOID)), 0);
  uint32_t finished = UINT32_MAX;
  if (tail) {
    EMIT(e, RETURN, answer);
  } else {
    move(e, result, sort ? nil(e) : answer);
    finished = jump(e);
  }
  patch(e, other, 1, here(e));
  patch(e, miss, 1, here(e));
  return finished;
}

static uint32_t call(Emit *e, LuaNode *n, unsigned flags) {
  if (((LuaModule *)e->module->lua)->scalar_output) {
    if (n->a->kind == LUA_INDEX) {
      if (n->op == LUA_OS_CLOCK) {
        /* ZX's C clock already yields whole process microseconds. */
        uint32_t ticks = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_C_CLOCK));
        return TEMP(e, ARITH, ZX_LUA_DIV, ticks, number(e, 1000000.0));
      }
      if (n->op == LUA_OS_COMPONENT_DATE) {
        char out[OS_COMPONENT_BYTES];
        size_t length = constant_date_text(e, n, out);
        if (length != SIZE_MAX) {
          return string(e, out, length);
        }
      }
      if (n->op == LUA_OS_DIFFERENCE && n->scalar_known) {
        /* Even when subtraction is constant, preserve all argument effects. */
        for (LuaNode *arg = n->list; arg; arg = arg->next) {
          expression(e, arg);
        }
        return number(e, n->number);
      }
      Words args = {0};
      push(e, &args, scalar_os_entry(e, n->op));
      if (n->op == LUA_OS_TIME || n->op == LUA_OS_CIVIL) {
        uint32_t fields[7];
        unsigned seen = 0;
        for (LuaNode *f = n->list->list; f; f = f->next) {
          fields[f->op] = expression(e, f->b);
          seen |= 1u << f->op;
        }
        int count = n->op == LUA_OS_CIVIL ? 6 : 7;
        for (int i = 0; i < count; i++) {
          push(e, &args,
               (seen & (1u << i)) ? fields[i]
               : i == 6           ? nil(e)
                                  : number(e, i == 3 ? 12 : 0));
        }
        return temporary(e, ZX_OP_CALL, args.data, args.count);
      }
      if (n->op == LUA_OS_DATE && !n->list) {
        push(e, &args, string(e, "%c", 2));
      }
      for (LuaNode *arg = n->list; arg; arg = arg->next) {
        push(e, &args, expression(e, arg));
      }
      if ((n->op == LUA_OS_DATE || n->op == LUA_OS_ZONE_DATE ||
           n->op == LUA_OS_COMPONENT_DATE) &&
          (!n->list || !n->list->next)) {
        push(e, &args, nil(e));
      }
      if (n->op == LUA_OS_DIFFERENCE && !n->list->next) {
        push(e, &args, number(e, 0));
      }
      return temporary(e, ZX_OP_CALL, args.data, args.count);
    }
    if (!strcmp(n->a->text, "type")) {
      if (n->op == LUA_OS_DATE_TYPE) {
        LuaNode *format = n->list->list;
        uint32_t time = format && format->next ? expression(e, format->next) : nil(e);
        if (!format || !format->length || format->text[0] != '!') {
          return TEMP(e, CALL, scalar_os_entry(e, LUA_OS_LOCAL_DATE_TYPE), time);
        }
        if (format->next && lua_scalar_integer(format->next)) {
          return string(e, "string", 6);
        }
        return TEMP(e, CALL, scalar_os_entry(e, LUA_OS_DATE_TYPE), TEMP(e, BOOLEAN, 1),
                    time);
      }
      static const char *const types[] = {"", "number", "string", "boolean", "nil"};
      uint32_t value = expression(e, n->list);
      if (n->list->scalar_kind == LUA_OPTIONAL_NUMBER ||
          n->list->scalar_kind == LUA_OPTIONAL_STRING) {
        return optional_text(e, n->list->scalar_kind, value, 1);
      }
      const char *type = types[n->list->scalar_kind];
      return string(e, type, strlen(type));
    }
    return scalar_print(e, n->list);
  }
  int keep = flags & ZX_LUA_KEEP;
  uint32_t callee = 0, object = 0;
  int found = 0;
  if (n->kind == LUA_METHOD) {
    object = expression(e, n->a);
    size_t count = 0;
    LuaNode *last = NULL;
    for (LuaNode *arg = n->list; arg; arg = arg->next, count++) {
      last = arg;
    }
    if (count <= 3 && !(last && is_multiple(last))) {
      /* Lua reads the method before it evaluates the arguments. */
      LuaNode key = {.kind = LUA_STRING, .text = n->text, .length = n->length};
      callee = literal_read(e, object, &key, nil(e));
      found = 1;
    }
  } else {
    callee = expression(e, n->a);
  }
  Words args = {0};
  int expands = 0;
  for (LuaNode *arg = n->list; arg; arg = arg->next) {
    if (!arg->next && is_multiple(arg)) {
      push(e, &args, arg->kind == LUA_VARARG ? e->varargs : call(e, arg, ZX_LUA_KEEP));
      expands = 1;
    } else {
      push(e, &args, expression(e, arg));
    }
  }
  /* A nested call almost always gives one value, and only an array can be a
     result pack. Test the value, so a single one is passed like any other
     argument; the fixed entry expands a pack. */
  int nested = expands && n->kind == LUA_CALL && args.count <= 3 &&
               last_argument(n)->kind != LUA_VARARG;
  if (nested) {
    expands = 0;
  }
  /* A Lua function takes its arguments as they are: it declares no parameter
     conversions and raises no argument errors, so a call site needs only the
     engine call. Everything else, including nil, keeps the module entry. */
  uint32_t direct = 0, finished = 0, plain = 0, pack = 0;
  int guarded = !expands && (n->kind != LUA_METHOD || found);
  uint32_t dense = UINT32_MAX;
  if (guarded) {
    direct = fresh(e);
    if (!nested) {
      dense = dense_call(e, n, callee, &args, keep, direct, 0);
    }
    if (nested) {
      uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE),
                          args.data[args.count - 1]);
      pack =
          EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_NE, tag, number(e, ZX_ARRAY)), 0);
    }
    uint32_t other = EMIT(e, BRANCH, lua_function_test(e, callee), 0);
    Words now = {0};
    push(e, &now, callee);
    if (found) {
      push(e, &now, object);
    }
    for (size_t i = 0; i < args.count; i++) {
      push(e, &now, args.data[i]);
    }
    move(e, direct, temporary(e, ZX_OP_CALL, now.data, now.count));
    /* Only an array can be a result pack or a tail request. */
    uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), direct);
    uint32_t test = compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_ARRAY));
    plain = EMIT(e, BRANCH, test, 0);
    move(e, direct,
         TEMP(e, CALL, entry(e, LUA_LIB_RESULT),
              number(e, (keep ? 1 : 0) + (found ? 2 : 0)), direct,
              found ? string(e, n->text, n->length) : name_value(e, n->a)));
    finished = jump(e);
    patch(e, other, 1, here(e));
    if (nested) {
      patch(e, pack, 1, here(e));
    }
  }
  uint32_t result = module_call(e, n, keep, expands, callee, object, found, &args);
  if (guarded) {
    move(e, direct, result);
    patch(e, plain, 1, here(e));
    patch(e, finished, 0, here(e));
    if (dense != UINT32_MAX) {
      patch(e, dense, 0, here(e));
    }
    return direct;
  }
  return result;
}

/* Evaluates an expression that may produce several values. */
static uint32_t multiple(Emit *e, LuaNode *n) {
  if (n->kind == LUA_VARARG) {
    return e->varargs;
  }
  return call(e, n, ZX_LUA_KEEP);
}

/* Evaluates LIST into exactly COUNT registers, following Lua's adjustment. */
static void values(Emit *e, LuaNode *list, size_t count, uint32_t *out) {
  size_t i = 0;
  for (LuaNode *n = list; n; n = n->next, i++) {
    /* A single destination already gets the first value from expression(). */
    if (!n->next && is_multiple(n) && i + 1 < count) {
      uint32_t pack = multiple(e, n);
      for (size_t k = i; k < count; k++) {
        out[k] =
            TEMP(e, CALL, entry(e, LUA_LIB_SELECT), pack, number(e, (double)(k - i)));
      }
      return;
    }
    uint32_t value = expression(e, n);
    if (i < count) {
      out[i] = value;
    }
  }
  for (; i < count; i++) {
    out[i] = nil(e);
  }
}

static uint32_t function_value(Emit *e, LuaFunction *function);

/* A constructor of distinct ASCII text fields only. */
static int is_record(const LuaNode *n) {
  for (const LuaNode *field = n->list; field; field = field->next) {
    if (field->kind == LUA_ITEM || field->a->kind != LUA_STRING) {
      return 0;
    }
    for (size_t i = 0; i < field->a->length; i++) {
      if ((unsigned char)field->a->text[i] >= 0x80) {
        return 0;
      }
    }
    for (const LuaNode *other = n->list; other != field; other = other->next) {
      if (other->a->length == field->a->length &&
          !memcmp(other->a->text, field->a->text, field->a->length)) {
        return 0;
      }
    }
  }
  return n->list != NULL;
}

static uint32_t record(Emit *e, LuaNode *n) {
  Words all = {0};
  push(e, &all, entry(e, LUA_LIB_RECORD));
  for (LuaNode *field = n->list; field; field = field->next) {
    uint32_t text = string(e, field->a->text, field->a->length);
    uint32_t hash = number(e, text_hash(field->a->text, field->a->length));
    uint32_t value = expression(e, field->b);
    push(e, &all, text);
    push(e, &all, hash);
    push(e, &all, value);
  }
  return temporary(e, ZX_OP_CALL, all.data, all.count);
}

static uint32_t table(Emit *e, LuaNode *n) {
  if (is_record(n)) {
    return record(e, n);
  }
  Words items = {0}, pairs = {0};
  uint32_t positional = 0;
  for (LuaNode *field = n->list; field; field = field->next) {
    if (field->kind == LUA_ITEM) {
      if (!field->next && is_multiple(field->a)) {
        /* The pack rides in the argument list; the module expands it. */
        push(e, &items, multiple(e, field->a));
      } else {
        push(e, &items, expression(e, field->a));
      }
      positional++;
    } else {
      push(e, &pairs, expression(e, field->a));
      push(e, &pairs, expression(e, field->b));
    }
  }
  Words all = {0};
  push(e, &all, entry(e, LUA_LIB_TABLE));
  push(e, &all, number(e, (double)positional));
  for (size_t i = 0; i < items.count; i++) {
    push(e, &all, items.data[i]);
  }
  for (size_t i = 0; i < pairs.count; i++) {
    push(e, &all, pairs.data[i]);
  }
  return temporary(e, ZX_OP_CALL, all.data, all.count);
}

static void concat_operands(Emit *e, LuaNode *n, Words *out) {
  if (n->kind == LUA_BINARY && n->op == LUA_OP_CONCAT) {
    concat_operands(e, n->a, out);
    concat_operands(e, n->b, out);
    return;
  }
  push(e, out, expression(e, n));
}

static int boolean_expression(const LuaNode *n) {
  while (n->kind == LUA_PAREN) {
    n = n->a;
  }
  if (n->kind == LUA_AND || n->kind == LUA_OR) {
    return boolean_expression(n->a) && boolean_expression(n->b);
  }
  return (n->kind == LUA_BINARY && n->op >= LUA_COMPARE_BASE &&
          n->op != LUA_OP_CONCAT) ||
         (n->kind == LUA_UNARY && n->op == ZX_LUA_NOT) || n->kind == LUA_TRUE ||
         n->kind == LUA_FALSE;
}

/* A whole-chunk proof gives scalar truth without a module call: every Number
 * and String is true, including zero, NaN and empty text. Unproven values keep
 * the Lua module's predicate. The expression has already been evaluated. */
static uint32_t predicate(Emit *e, const LuaNode *n, uint32_t value, int invert) {
  const LuaModule *lua = e->module->lua;
  int scalar = (lua->scalar_output || lua->numeric_locals) ? n->scalar_kind : 0;
  if (scalar == LUA_SCALAR_NUMBER || scalar == LUA_SCALAR_STRING) {
    value = TEMP(e, BOOLEAN, 1);
  } else if (scalar == LUA_SCALAR_NIL) {
    value = TEMP(e, BOOLEAN, 0);
  } else if (scalar != LUA_SCALAR_BOOLEAN && !boolean_expression(n)) {
    value = TEMP(e, CALL, entry(e, LUA_LIB_TEST), value);
  }
  return invert ? TEMP(e, UNARY, 0, value) : value;
}

/* An expression's final temporary has no other users here. Put its value
   straight into the destination. A logical expression has several exits,
   and a reference to an existing local must remain a copy. */
static void expression_into(Emit *e, LuaNode *n, uint32_t target) {
  uint32_t first = e->registers;
  uint32_t value = expression(e, n);
  while (n->kind == LUA_PAREN) {
    n = n->a;
  }
  if (value >= first && value + 1 == e->registers && n->kind != LUA_AND &&
      n->kind != LUA_OR) {
    ZxInstruction *last = &output(e)->code[here(e) - 1];
    if (last->args[0] == value) {
      last->args[0] = target;
      e->registers--;
      return;
    }
  }
  move(e, target, value);
}

static void resolve_branches(Emit *e, Words *branches, uint32_t target) {
  for (size_t i = 0; i < branches->count; i++) {
    patch(e, branches->data[i], 1, target);
  }
}

/* All short-circuit exits in a chain of like operators select the same
   result. Jump straight to its consumer instead of retesting the selected
   value at each enclosing node. Preserve Lua's actual operand, including nil. */
static void logical_chain(Emit *e, LuaNode *n, uint32_t result, Words *exits) {
  LuaNode *left = n->a;
  if (left->kind == n->kind) {
    logical_chain(e, left, result, exits);
    /* Only the final operand of the nested chain reaches this test. */
    left = left->b;
  } else {
    expression_into(e, left, result);
  }
  uint32_t test = predicate(e, left, result, n->kind == LUA_OR);
  push(e, exits, EMIT(e, BRANCH, test, 0));
  expression_into(e, n->b, result);
}

static uint32_t logical(Emit *e, LuaNode *n) {
  Words exits = {0};
  uint32_t result = fresh(e);
  logical_chain(e, n, result, &exits);
  resolve_branches(e, &exits, here(e));
  return result;
}

/* Contents identify a loadable file, as love_compile_chunk computes them for the
   text it is asked to run. */
static uint32_t chunk_key(Emit *e, const Source *source) {
  uint32_t a = 2166136261u, b = 0;
  for (size_t i = 0; i < source->length; i++) {
    unsigned char c = (unsigned char)source->text[i];
    a = (a ^ c) * 16777619u;
    b = (b ^ c) * 0x5bd1e995u;
    b ^= b >> 15;
  }
  char key[48];
  int length = snprintf(key, sizeof key, "%zu:%08x%08x", source->length, a, b);
  return string(e, key, (size_t)length);
}

/* A resolved foreign import creates a fresh record. Its unread fields are
 * unobservable only when the local never escapes, changes or uses a computed
 * key. Method calls pass the record as self. Debuggers and runtime loaders can
 * observe private locals or captures even without an explicit reference. */
static LuaVar *import_local(const LuaNode *nodes, const LuaNode *require) {
  for (const LuaNode *n = nodes; n; n = n->next) {
    if (n->kind == LUA_LOCAL_STATEMENT && n->list == require && !require->next &&
        n->vars && !n->vars->next) {
      return n->vars;
    }
    LuaVar *var = import_local(n->a, require);
    if (!var) {
      var = import_local(n->b, require);
    }
    if (!var) {
      var = import_local(n->c, require);
    }
    if (!var) {
      var = import_local(n->d, require);
    }
    if (!var) {
      var = import_local(n->list, require);
    }
    if (!var && n->function) {
      var = import_local(n->function->body, require);
    }
    if (var) {
      return var;
    }
  }
  return NULL;
}

static int import_environment(const LuaNode *nodes, const LuaNode *parent,
                              int writing) {
  for (const LuaNode *n = nodes; n; n = n->next) {
    if (n->kind == LUA_GLOBAL) {
      if (writing) {
        return 0;
      }
      if (!strcmp(n->text, "require")) {
        if (!parent || parent->kind != LUA_REQUIRE || parent->a != n) {
          return 0;
        }
      } else if (strcmp(n->text, "table") && strcmp(n->text, "print")) {
        return 0;
      }
    }
    if (!import_environment(n->a, n, writing || n->kind == LUA_ASSIGN) ||
        !import_environment(n->b, n, writing) ||
        !import_environment(n->c, n, writing) ||
        !import_environment(n->d, n, writing) || !import_environment(n->list, n, 0) ||
        (n->function && !import_environment(n->function->body, NULL, 0))) {
      return 0;
    }
  }
  return 1;
}

static int import_fields(const LuaNode *nodes, const LuaNode *parent, const LuaVar *var,
                         const ZxModule *module, const ZxProgram *program,
                         unsigned char *used, int writing) {
  for (const LuaNode *n = nodes; n; n = n->next) {
    if ((n->kind == LUA_LOCAL || n->kind == LUA_UPVALUE) && n->var == var) {
      if (writing || !parent || parent->kind != LUA_INDEX || parent->a != n ||
          !parent->b || parent->b->kind != LUA_STRING) {
        return 0;
      }
      const LuaNode *key = parent->b;
      for (size_t j = 0; j < key->length; j++) {
        if ((unsigned char)key->text[j] >= 128) {
          return 0;
        }
      }
      for (uint32_t i = 0; i < module->export_count; i++) {
        const ZxHeap *name = program->strings[module->exports[i].name].heap;
        if (name->length != key->length) {
          continue;
        }
        size_t j = 0;
        while (j < key->length && name->text[j] == (unsigned char)key->text[j]) {
          j++;
        }
        if (j == key->length) {
          used[i] = 1;
        }
      }
    }
    if (!import_fields(n->a, n, var, module, program, used,
                       writing || n->kind == LUA_ASSIGN) ||
        !import_fields(n->b, n, var, module, program, used, writing) ||
        !import_fields(n->c, n, var, module, program, used, writing) ||
        !import_fields(n->d, n, var, module, program, used, writing) ||
        !import_fields(n->list, n, var, module, program, used, 0) ||
        (n->function &&
         !import_fields(n->function->body, NULL, var, module, program, used, 0))) {
      return 0;
    }
  }
  return 1;
}

/* A returned root value can be imported by another image, including one
 * containing a debugger. Do not enter nested function bodies here. */
static int publishes_result(const LuaNode *nodes) {
  for (const LuaNode *n = nodes; n; n = n->next) {
    if ((n->kind == LUA_RETURN && n->list) || publishes_result(n->a) ||
        publishes_result(n->b) || publishes_result(n->c) || publishes_result(n->d) ||
        publishes_result(n->list)) {
      return 1;
    }
  }
  return 0;
}

static unsigned char *private_import(Emit *e, LuaNode *require,
                                     const ZxModule *module) {
  if (e->runtime_chunk) {
    return NULL;
  }
  const LuaModule *lua = e->module->lua;
  LuaVar *var = import_local(lua->chunk->body, require);
  if (!var || var->function != lua->chunk || e->frontend->package_entry) {
    return NULL;
  }
  const SourceModule *root = e->frontend->entry;
  if (root->lua &&
      !(root->source.length > 7 && !strncmp(root->source.text, "--!view", 7) &&
        strchr("\r\n", root->source.text[7])) &&
      publishes_result(((const LuaModule *)root->lua)->chunk->body)) {
    return NULL;
  }
  for (SourceModule *source = e->frontend->modules; source; source = source->next) {
    if (strstr(source->path, "/lua/debug.c") ||
        strstr(source->path, "/lua/package.c")) {
      return NULL;
    }
    const LuaModule *other = source->lua;
    if (other &&
        (other->loadable || !import_environment(other->chunk->body, NULL, 0))) {
      return NULL;
    }
  }
  /* The linker checks live frame/capture observers after every module has
   * emitted. Unused standard-library reflection helpers do not inhibit this. */
  const ZxProgram *program = &e->frontend->runtime->program;
  for (uint32_t i = 0; i < program->module_count; i++) {
    char *identity =
        zx_to_utf8(e->frontend->runtime, program->strings[program->modules[i].id]);
    int observes =
        strstr(identity, "/lua/debug.c") || strstr(identity, "/lua/package.c");
    free(identity);
    if (observes) {
      return NULL;
    }
  }
  unsigned char *used = source_alloc(e->scratch, module->export_count);
  if (!import_fields(lua->chunk->body, NULL, var, module, program, used, 0)) {
    return NULL;
  }
  return used;
}

static uint32_t require_value(Emit *e, LuaNode *n, int discarded) {
  SourceModule *m = n->module;
  if (m->file_only) {
    /* Nothing runs this file at the start. The first require does. */
    uint32_t key = chunk_key(e, &m->source);
    return TEMP(e, CALL, entry(e, LUA_LIB_CHUNK_REQUIRE), number(e, m->index), key,
                environment(e));
  }
  ZxProgram *p = &e->frontend->runtime->program;
  if (m->lua) {
    return TEMP(e, GLOBAL_GET, (uint32_t)m->index, MODULE_RESULT);
  }
  ZxModule *module = &p->modules[m->index];
  Arena *arena = &e->frontend->arena;
  SourcePrivateRecord *record = source_alloc(arena, sizeof *record);
  *record = (SourcePrivateRecord){.function = e->index,
                                  .module = m->index,
                                  .count = module->export_count,
                                  .next = e->module->private_records};
  e->module->private_records = record;
  if (discarded) {
    /* Reading plain export slots only constructs an unobserved namespace. */
    return 0;
  }
  Words all = {0};
  uint32_t result = fresh(e);
  push(e, &all, result);
  Words fields = {0};
  const unsigned char *used = private_import(e, n, module);
  if (used) {
    record->loads = source_alloc(arena, module->export_count * sizeof(uint32_t));
    record->used = source_alloc(arena, module->export_count);
    memcpy(record->used, used, module->export_count);
  }
  for (uint32_t i = 0; i < module->export_count; i++) {
    if (used) {
      record->loads[i] = here(e);
    }
    push(e, &fields, module->exports[i].name);
    push(e, &fields, TEMP(e, GLOBAL_GET, (uint32_t)m->index, module->exports[i].slot));
  }
  for (size_t i = 0; i < fields.count; i++) {
    push(e, &all, fields.data[i]);
  }
  uint32_t object = emit_words(e, ZX_OP_OBJECT, all.data, all.count);
  if (used) {
    record->object = object;
    record->arguments = source_alloc(&e->frontend->arena, all.count * sizeof(uint32_t));
    memcpy(record->arguments, all.data, all.count * sizeof(uint32_t));
  }
  return result;
}

/* Frontend proofs, not guesses from initializers or current register contents.
   A private scalar chunk proves numeric bindings preserve Number. Otherwise
   loop bindings qualify only when their whole body leaves them alone.
   Captured bindings remain cells and never acquire this proof. */
static int numeric_expression(Emit *e, const LuaNode *n) {
  if (!n) {
    return 0;
  }
  const LuaModule *lua = e->module->lua;
  if ((lua->scalar_output || lua->numeric_locals) &&
      n->scalar_kind == LUA_SCALAR_NUMBER) {
    return 1;
  }
  switch (n->kind) {
  case LUA_NUMBER:
    return 1;
  case LUA_PAREN:
    return numeric_expression(e, n->a);
  case LUA_UNARY:
    return n->op == ZX_LUA_UNM && numeric_expression(e, n->a);
  case LUA_BINARY:
    return n->op <= ZX_LUA_DIV && numeric_expression(e, n->a) &&
           numeric_expression(e, n->b);
  case LUA_LOCAL:
    for (Loop *loop = e->loop; loop; loop = loop->parent) {
      if (loop->number == n->var) {
        return 1;
      }
    }
    return 0;
  default:
    return 0;
  }
}

/* ZX01 float predicates preserve unordered comparisons, including ~= for NaN. */
static uint32_t compare_numbers(Emit *e, int op, uint32_t a, uint32_t b) {
  static const uint32_t predicates[] = {0, 1, 10, 11, 12, 13};
  return TEMP(e, TYPED_COMPARE, ZX01_F64, predicates[op], a, b);
}

static int nonnumeric_expression(const LuaNode *n) {
  while (n->kind == LUA_PAREN) {
    n = n->a;
  }
  return n->kind == LUA_NIL || n->kind == LUA_STRING || n->kind == LUA_TABLE ||
         n->kind == LUA_FUNCTION || boolean_expression(n);
}

static void guard_number(Emit *e, Words *other, uint32_t value) {
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), value);
  uint32_t numeric = compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_NUMBER));
  push(e, other, EMIT(e, BRANCH, numeric, 0));
}

static uint32_t comparison(Emit *e, LuaNode *n, int op) {
  uint32_t a = expression(e, n->a);
  uint32_t b = expression(e, n->b);
  int left = numeric_expression(e, n->a), right = numeric_expression(e, n->b);
  if (left && right) {
    return compare_numbers(e, op, a, b);
  }
  if (op == ZX_LUA_EQ || op == ZX_LUA_NE) {
    const LuaModule *lua = e->module->lua;
    if (lua->scalar_output && n->a->scalar_kind && n->b->scalar_kind) {
      /* This closed proof admits only primitives, with valid UTF-8 strings
       * and one nil representation. Equality needs neither conversion nor
       * a metamethod, including when the operands have different types. */
      uint32_t same = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), a, b);
      return compare_numbers(e, op, same, number(e, 1));
    }
    /* With a number or Boolean on either side, neither nil equivalence,
       byte conversion nor __eq can apply. SAME_VALUE returns zero or one. */
    if (left || right || boolean_expression(n->a) || boolean_expression(n->b)) {
      uint32_t same = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), a, b);
      return compare_numbers(e, op, same, number(e, 1));
    }
  }
  if (nonnumeric_expression(n->a) || nonnumeric_expression(n->b)) {
    return TEMP(e, CALL, entry(e, LUA_LIB_COMPARE), number(e, op), a, b);
  }

  /* Evaluate both operands once before testing their tags. Only unbox on
     the numeric edge. All other pairs retain the module's operand order,
     nil and string equivalence, metamethods and diagnostics. */
  Words other = {0};
  uint32_t result = fresh(e);
  if (!left) {
    guard_number(e, &other, a);
  }
  if (!right) {
    guard_number(e, &other, b);
  }
  move(e, result, compare_numbers(e, op, a, b));
  uint32_t done = jump(e);
  resolve_branches(e, &other, here(e));
  move(e, result, TEMP(e, CALL, entry(e, LUA_LIB_COMPARE), number(e, op), a, b));
  patch(e, done, 0, here(e));
  return result;
}

/* Numbers need no call for + - * and /. Everything else goes to the module,
   which converts strings, calls metamethods and names the operands. */
static uint32_t arithmetic(Emit *e, LuaNode *n) {
  uint32_t a = expression(e, n->a), b = expression(e, n->b);
  int left = numeric_expression(e, n->a), right = numeric_expression(e, n->b);
  if (((LuaModule *)e->module->lua)->scalar_output) {
    if (n->a->scalar_kind == LUA_OPTIONAL_NUMBER) {
      require_scalar_number(e, n->a, a, 0);
    }
    if (n->b->scalar_kind == LUA_OPTIONAL_NUMBER) {
      require_scalar_number(e, n->b, b, 0);
    }
    return TEMP(e, ARITH, (uint32_t)n->op, a, b);
  }
  int direct = n->op <= ZX_LUA_DIV;
  if (direct && left && right) {
    return TEMP(e, ARITH, (uint32_t)n->op, a, b);
  }
  direct = direct && !nonnumeric_expression(n->a) && !nonnumeric_expression(n->b);
  Words other = {0};
  uint32_t result = fresh(e), done = 0;
  if (direct) {
    if (!left) {
      guard_number(e, &other, a);
    }
    if (!right) {
      guard_number(e, &other, b);
    }
    move(e, result, TEMP(e, ARITH, (uint32_t)n->op, a, b));
    done = jump(e);
    resolve_branches(e, &other, here(e));
  }
  uint32_t first = name_value(e, n->a), second = name_value(e, n->b);
  move(e, result,
       TEMP(e, CALL, entry(e, LUA_LIB_ARITH), number(e, (double)n->op), a, b, first,
            second));
  if (direct) {
    patch(e, done, 0, here(e));
  }
  return result;
}

static int assigns_binding(const LuaNode *n, const LuaVar *var) {
  for (; n; n = n->next) {
    if (n->kind == LUA_ASSIGN) {
      for (const LuaNode *target = n->a; target; target = target->next) {
        if (target->kind == LUA_LOCAL && target->var == var) {
          return 1;
        }
      }
    }
    if (assigns_binding(n->a, var) || assigns_binding(n->b, var) ||
        assigns_binding(n->c, var) || assigns_binding(n->d, var) ||
        assigns_binding(n->list, var)) {
      return 1;
    }
  }
  return 0;
}

/* A call, including a metamethod or debug.setlocal reached indirectly, may
   change even an uncaptured local. Keep the whole repeated body free of such
   effects before carrying its binding through a typed storage read. Nested
   loops are conservatively excluded because their backedges repeat effects
   without redeclaring the outer binding. */
static int may_call(Emit *e, const LuaNode *n) {
  for (; n; n = n->next) {
    switch (n->kind) {
    case LUA_CALL:
    case LUA_METHOD:
    case LUA_REQUIRE:
    case LUA_GLOBAL:
    case LUA_INDEX:
    case LUA_TABLE:
    case LUA_NUMERIC_FOR:
    case LUA_GENERIC_FOR:
    case LUA_WHILE:
    case LUA_REPEAT:
      return 1;
    case LUA_BINARY:
      if (!numeric_expression(e, n->a) || !numeric_expression(e, n->b)) {
        return 1;
      }
      break;
    case LUA_UNARY:
      if (n->op != ZX_LUA_NOT &&
          (n->op != ZX_LUA_UNM || !numeric_expression(e, n->a))) {
        return 1;
      }
      break;
    default:
      break;
    }
    if (may_call(e, n->a) || may_call(e, n->b) || may_call(e, n->c) ||
        may_call(e, n->d) || may_call(e, n->list)) {
      return 1;
    }
  }
  return 0;
}

/* Only ASCII literals have identical byte and text code units. The pool
   index is a hint local to this compilation and need not survive linking. */
static uint32_t literal_read(Emit *e, uint32_t object, LuaNode *key, uint32_t name) {
  int ascii;
  uint32_t id = string_index(e, key->text, key->length, &ascii);
  uint32_t value = TEMP(e, STRING, id);
  if (ascii) {
    uint32_t hash = number(e, text_hash(key->text, key->length));
    return TEMP(e, CALL, entry(e, LUA_LIB_ASCII_FIELD), object, value, name, hash);
  }
  value = TEMP(e, CALL, entry(e, LUA_LIB_LITERAL), value);
  return TEMP(e, CALL, entry(e, LUA_LIB_INDEX), object, value, name);
}

static uint32_t expression(Emit *e, LuaNode *n) {
  switch (n->kind) {
  case LUA_NIL:
    return nil(e);
  case LUA_TRUE:
    return TEMP(e, BOOLEAN, 1);
  case LUA_FALSE:
    return TEMP(e, BOOLEAN, 0);
  case LUA_NUMBER:
    return number(e, n->number);
  case LUA_STRING:
    return string(e, n->text, n->length);
  case LUA_VARARG:
    return TEMP(e, CALL, entry(e, LUA_LIB_SELECT), e->varargs, number(e, 0));
  case LUA_FUNCTION:
    return function_value(e, n->function);
  case LUA_TABLE:
    return table(e, n);
  case LUA_BINARY:
    if (n->op == LUA_OP_CONCAT) {
      if (((LuaModule *)e->module->lua)->scalar_output) {
        uint32_t a = expression(e, n->a), b = expression(e, n->b);
        a = scalar_text(e, n->a, a);
        b = scalar_text(e, n->b, b);
        return TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_JOIN), a, b);
      }
      Words operands = {0};
      concat_operands(e, n, &operands);
      Words all = {0};
      push(e, &all, entry(e, LUA_LIB_CONCAT));
      for (size_t i = 0; i < operands.count; i++) {
        push(e, &all, operands.data[i]);
      }
      return temporary(e, ZX_OP_CALL, all.data, all.count);
    } else if (n->op >= LUA_COMPARE_BASE) {
      return comparison(e, n, n->op - LUA_COMPARE_BASE);
    } else {
      return arithmetic(e, n);
    }
  case LUA_UNARY: {
    uint32_t a = expression(e, n->a);
    if (n->op == ZX_LUA_NOT) {
      return predicate(e, n->a, a, 1);
    }
    if (n->op == ZX_LUA_UNM && numeric_expression(e, n->a)) {
      return TEMP(e, UNARY, 1, a);
    }
    if (n->op == ZX_LUA_LEN) {
      if (((LuaModule *)e->module->lua)->scalar_output && n->scalar_known &&
          n->scalar_kind == LUA_SCALAR_NUMBER) {
        return number(e, n->number);
      }
      return TEMP(e, CALL, entry(e, LUA_LIB_LENGTH), a);
    }
    return TEMP(e, CALL, entry(e, LUA_LIB_UNARY), number(e, (double)n->op), a);
  }
  case LUA_AND:
  case LUA_OR:
    return logical(e, n);
  case LUA_LOCAL:
    /* Debug-visible locals use dynamic cells in the shared graph. Carry the
       frontend proof across that storage boundary explicitly. */
    if (numeric_expression(e, n)) {
      return TEMP(e, TYPED_UNBOX, ZX01_F64, n->var->slot);
    }
    return n->var->captured ? TEMP(e, LOCAL_GET, n->var->slot) : n->var->slot;
  case LUA_UPVALUE:
    return TEMP(e, CAPTURE_GET, (uint32_t)n->upvalue);
  case LUA_GLOBAL: {
    uint32_t missing = nil(e);
    return literal_read(e, environment(e), n, missing);
  }
  case LUA_INDEX: {
    if (((LuaModule *)e->module->lua)->scalar_output) {
      LuaNode *format = n->a->list;
      OsCivil civil;
      if (constant_utc(format, &civil, n->op)) {
        expression(e, format->next);
        return number(e, os_civil_field(&civil, n->op));
      }
      uint32_t utc = TEMP(e, BOOLEAN, format->text[0] == '!');
      uint32_t time = format->next ? expression(e, format->next) : nil(e);
      uint32_t field =
          TEMP(e, CALL, scalar_os_entry(e, LUA_OS_FIELD), utc, time, number(e, n->op));
      require_scalar_number(e, n->a, field, 1);
      return field;
    }
    uint32_t object = expression(e, n->a);
    if (n->b->kind == LUA_STRING) {
      return literal_read(e, object, n->b, name_value(e, n->a));
    }
    uint32_t key = expression(e, n->b);
    return TEMP(e, CALL, entry(e, LUA_LIB_INDEX), object, key, name_value(e, n->a));
  }
  case LUA_CALL:
  case LUA_METHOD:
    return call(e, n, 0);
  case LUA_REQUIRE:
    return require_value(e, n, 0);
  case LUA_PAREN:
    return expression(e, n->a);
  default:
    error_at(e, n->start, "%s", "unsupported Lua expression");
  }
}

/* A condition needs control flow only. Branch directly from each operand
   without materializing the selected value of every enclosing and/or. */
static void condition(Emit *e, LuaNode *n, int when_true, Words *exits) {
  if (n->kind == LUA_PAREN) {
    condition(e, n->a, when_true, exits);
    return;
  }
  if (n->kind == LUA_UNARY && n->op == ZX_LUA_NOT) {
    condition(e, n->a, !when_true, exits);
    return;
  }
  if (n->kind == LUA_AND || n->kind == LUA_OR) {
    Words skip = {0};
    int short_circuit = n->kind == LUA_OR;
    condition(e, n->a, short_circuit, short_circuit == when_true ? exits : &skip);
    condition(e, n->b, when_true, exits);
    resolve_branches(e, &skip, here(e));
    return;
  }
  if (when_true && n->kind == LUA_BINARY &&
      (n->op == LUA_COMPARE_BASE + ZX_LUA_EQ ||
       n->op == LUA_COMPARE_BASE + ZX_LUA_NE)) {
    /* Only equality has an exact inverse even with NaN and metamethods:
       branch on the opposite comparison instead of negating the result. */
    int inverse = n->op == LUA_COMPARE_BASE + ZX_LUA_EQ ? ZX_LUA_NE : ZX_LUA_EQ;
    uint32_t test = comparison(e, n, inverse);
    push(e, exits, EMIT(e, BRANCH, test, 0));
    return;
  }
  uint32_t test = predicate(e, n, expression(e, n), when_true);
  push(e, exits, EMIT(e, BRANCH, test, 0));
}

/* Statements */

/* A target's constant text key. Its assignment materializes the key. */
static const LuaNode *literal_key(const LuaNode *target) {
  if (target->kind == LUA_GLOBAL) {
    return target;
  }
  return target->kind == LUA_INDEX && target->b->kind == LUA_STRING ? target->b : NULL;
}

static void assign(Emit *e, LuaNode *target, uint32_t object, uint32_t key,
                   uint32_t value) {
  switch (target->kind) {
  case LUA_LOCAL:
    if (target->var->captured) {
      EMIT(e, LOCAL_SET, target->var->slot, value);
    } else {
      move(e, target->var->slot, value);
    }
    break;
  case LUA_UPVALUE:
    EMIT(e, CAPTURE_SET, (uint32_t)target->upvalue, value);
    break;
  case LUA_GLOBAL:
  case LUA_INDEX: {
    const LuaNode *name = literal_key(target);
    int ascii = 0;
    if (name) {
      uint32_t id = string_index(e, name->text, name->length, &ascii);
      if (ascii) {
        uint32_t text = TEMP(e, STRING, id);
        uint32_t which = number(e, text_hash(name->text, name->length));
        TEMP(e, CALL, entry(e, LUA_LIB_ASCII_STORE), object, text, value, which);
        break;
      }
      key = string(e, name->text, name->length);
    }
    TEMP(e, CALL, entry(e, LUA_LIB_SET_INDEX), object, key, value, nil(e));
    break;
  }
  default:
    error_at(e, target->start, "%s", "cannot assign here");
  }
}

/* A plain local is read straight from its register. In a multiple
   assignment, copy such reads when one of the targets is that local, so every
   value, table and key is evaluated before anything is assigned. */
static uint32_t stable(Emit *e, LuaNode *targets, uint32_t value) {
  for (LuaNode *t = targets; t; t = t->next) {
    if (t->kind == LUA_LOCAL && !t->var->captured && t->var->slot == value) {
      uint32_t copy = fresh(e);
      move(e, copy, value);
      return copy;
    }
  }
  return value;
}

static void assignment(Emit *e, LuaNode *n) {
  /* Keep the explicit accumulator move used by ZX loop reductions. */
  if (!e->loop && !n->a->next && n->a->kind == LUA_LOCAL && !n->a->var->captured &&
      n->list && !n->list->next) {
    expression_into(e, n->list, n->a->var->slot);
    return;
  }
  size_t count = 0;
  for (LuaNode *t = n->a; t; t = t->next) {
    count++;
  }
  uint32_t local[3];
  uint32_t *objects =
      count <= 1 ? local : scratch_array(e, NULL, 0, count, 3 * sizeof *objects);
  uint32_t *keys = objects + count;
  uint32_t *results = keys + count;
  size_t i = 0;
  for (LuaNode *t = n->a; t; t = t->next, i++) {
    objects[i] = keys[i] = 0;
    if (t->kind == LUA_INDEX) {
      objects[i] = expression(e, t->a);
      keys[i] = literal_key(t) ? 0 : expression(e, t->b);
    } else if (t->kind == LUA_GLOBAL) {
      objects[i] = environment(e);
    }
  }
  values(e, n->list, count, results);
  if (count > 1) {
    for (i = 0; i < count; i++) {
      objects[i] = stable(e, n->a, objects[i]);
      keys[i] = stable(e, n->a, keys[i]);
      results[i] = stable(e, n->a, results[i]);
    }
  }
  i = 0;
  for (LuaNode *t = n->a; t; t = t->next, i++) {
    assign(e, t, objects[i], keys[i], results[i]);
  }
}

static void local_statement(Emit *e, LuaNode *n) {
  if (n->vars && !n->vars->next && !n->vars->captured && n->list && !n->list->next) {
    n->vars->slot = fresh(e);
    debug_local(e, n->vars);
    expression_into(e, n->list, n->vars->slot);
    return;
  }
  size_t count = 0;
  for (LuaVar *v = n->vars; v; v = v->next) {
    count++;
    if (!v->captured) {
      v->slot = fresh(e);
    }
  }
  uint32_t local;
  uint32_t *results =
      count <= 1 ? &local : scratch_array(e, NULL, 0, count, sizeof *results);
  values(e, n->list, count, results);
  size_t i = 0;
  for (LuaVar *v = n->vars; v; v = v->next, i++) {
    if (v->captured) {
      declare(e, v, results[i]);
    } else {
      move(e, v->slot, results[i]);
      debug_local(e, v);
    }
  }
}

/* Registers that a statement's new locals keep after it ends. */
static uint32_t kept_registers(LuaNode *n) {
  uint32_t kept = 0;
  if (n->kind == LUA_LOCAL_STATEMENT || n->kind == LUA_LOCAL_FUNCTION) {
    for (LuaVar *v = n->vars; v; v = v->next) {
      kept += !v->captured;
      if (n->kind == LUA_LOCAL_FUNCTION) {
        break;
      }
    }
  }
  return kept;
}

static void local_function(Emit *e, LuaNode *n) {
  LuaVar *var = n->vars;
  if (var->captured) {
    var->slot = e->locals++;
    EMIT(e, LOCAL_NEW, var->slot, nil(e));
    uint32_t value = function_value(e, n->list->function);
    EMIT(e, LOCAL_SET, var->slot, value);
  } else {
    var->slot = fresh(e);
    move(e, var->slot, function_value(e, n->list->function));
  }
}

/* Lua keeps the caller's frame for a library function. The module names the
   one it last met in a tail call, so the same call runs it directly. */
static void tail_library(Emit *e, LuaNode *n, uint32_t callee, const Words *args) {
  uint32_t last = TEMP(e, GET, entry(e, LUA_LIB_TAIL_LIBRARY), number(e, 0));
  uint32_t known = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_SAME_VALUE), callee, last);
  uint32_t other =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_EQ, known, number(e, 1)), 0);
  Words now = {0};
  push(e, &now, callee);
  for (size_t i = 0; i < args->count; i++) {
    push(e, &now, args->data[i]);
  }
  uint32_t direct = temporary(e, ZX_OP_CALL, now.data, now.count);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), direct);
  uint32_t array =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_NE, tag, number(e, ZX_ARRAY)), 0);
  EMIT(e, RETURN, direct);
  patch(e, array, 1, here(e));
  EMIT(e, RETURN,
       TEMP(e, CALL, entry(e, LUA_LIB_RESULT), number(e, 1), direct,
            name_value(e, n->a)));
  patch(e, other, 1, here(e));
}

/* return f(...) reuses the caller's C stack: the module entry returns a
   tail-call request that zx_call_values follows. */
static void tail_call(Emit *e, LuaNode *n) {
  Words args = {0};
  int expands = 0;
  uint32_t object = 0, callee = 0;
  if (n->kind == LUA_METHOD) {
    object = expression(e, n->a);
  } else {
    callee = expression(e, n->a);
  }
  for (LuaNode *arg = n->list; arg; arg = arg->next) {
    if (!arg->next && is_multiple(arg)) {
      push(e, &args, multiple(e, arg));
      expands = 1;
    } else {
      push(e, &args, expression(e, arg));
    }
  }
  if (n->kind != LUA_METHOD && args.count <= 3 &&
      (!expands || last_argument(n)->kind != LUA_VARARG)) {
    if (!expands) {
      dense_call(e, n, callee, &args, 1, 0, 1);
      tail_library(e, n, callee, &args);
    }
    uint32_t operands[7];
    operands[1] = number(e, (double)args.count);
    operands[2] = callee;
    operands[3] = name_value(e, n->a);
    uint32_t none = args.count < 3 ? nil(e) : 0;
    for (size_t i = 0; i < 3; i++) {
      operands[4 + i] = i < args.count ? args.data[i] : none;
    }
    operands[0] = entry(e, LUA_LIB_TAIL_FIXED);
    uint32_t request = temporary(e, ZX_OP_CALL, operands, 7);
    EMIT(e, RETURN, request);
    return;
  }
  Words all = {0};
  push(e, &all, entry(e, n->kind == LUA_METHOD ? LUA_LIB_METHOD_TAIL : LUA_LIB_TAIL));
  if (n->kind == LUA_METHOD) {
    push(e, &all, object);
    push(e, &all, string(e, n->text, n->length));
  } else {
    push(e, &all, callee);
    push(e, &all, name_value(e, n->a));
  }
  for (size_t i = 0; i < args.count; i++) {
    push(e, &all, args.data[i]);
  }
  uint32_t result = temporary(e, ZX_OP_CALL, all.data, all.count);
  EMIT(e, RETURN, result);
}

/* A result pack of at most three single values through the fixed entry,
   with nil in the unused parameters. The entry is read just before the call. */
static uint32_t fixed_values(Emit *e, const uint32_t *values, size_t count) {
  uint32_t operands[5];
  operands[1] = number(e, (double)count);
  uint32_t none = count < 3 ? nil(e) : 0;
  for (size_t i = 0; i < 3; i++) {
    operands[2 + i] = i < count ? values[i] : none;
  }
  operands[0] = entry(e, LUA_LIB_VALUES_FIXED);
  return temporary(e, ZX_OP_CALL, operands, 5);
}

static void return_statement(Emit *e, LuaNode *n) {
  if (e->is_chunk && !e->runtime_chunk) {
    if (n->list) {
      uint32_t value = is_multiple(n->list) && n->list->kind != LUA_VARARG
                           ? TEMP(e, CALL, entry(e, LUA_LIB_SELECT),
                                  multiple(e, n->list), number(e, 0))
                           : expression(e, n->list);
      for (LuaNode *rest = n->list->next; rest; rest = rest->next) {
        expression(e, rest);
      }
      EMIT(e, GLOBAL_SET, (uint32_t)e->module->index, MODULE_RESULT, value);
      EMIT(e, RETURN, value);
      return;
    }
    EMIT(e, RETURN, nil(e));
    return;
  }
  if (!n->list) {
    EMIT(e, RETURN, fixed_values(e, NULL, 0));
    return;
  }
  if (!n->list->next && (n->list->kind == LUA_CALL || n->list->kind == LUA_METHOD)) {
    tail_call(e, n->list);
    return;
  }
  if (!n->list->next) {
    uint32_t value =
        is_multiple(n->list) ? multiple(e, n->list) : expression(e, n->list);
    EMIT(e, RETURN, value);
    return;
  }
  Words values = {0};
  int expands = 0;
  for (LuaNode *v = n->list; v; v = v->next) {
    if (!v->next && is_multiple(v)) {
      push(e, &values, multiple(e, v));
      expands = 1;
    } else {
      push(e, &values, expression(e, v));
    }
  }
  if (values.count <= 3 && (!expands || last_argument(n)->kind != LUA_VARARG)) {
    EMIT(e, RETURN, fixed_values(e, values.data, values.count));
    return;
  }
  Words all = {0};
  push(e, &all, entry(e, LUA_LIB_VALUES));
  for (size_t i = 0; i < values.count; i++) {
    push(e, &all, values.data[i]);
  }
  EMIT(e, RETURN, temporary(e, ZX_OP_CALL, all.data, all.count));
}

static void enter_loop(Emit *e, Loop *loop) {
  *loop = (Loop){.parent = e->loop};
  e->loop = loop;
}

static void leave_loop(Emit *e, Loop *loop, uint32_t end) {
  for (size_t i = 0; i < loop->breaks.count; i++) {
    patch(e, loop->breaks.data[i], 0, end);
  }
  e->loop = loop->parent;
}

/* Registers from MARK on hold only values of finished statements; clearing
   them lets the collector free those values and empties weak table slots. */
static void clear_registers(Emit *e, uint32_t mark) {
  if (e->registers > mark) {
    EMIT(e, CLEAR, mark, e->registers - mark);
  }
}

static void scoped_block(Emit *e, LuaNode *statements) {
  enter_block(e);
  uint32_t mark = e->registers;
  lower_block(e, statements);
  clear_registers(e, mark);
  leave_block(e);
}

static void if_statement(Emit *e, LuaNode *n) {
  Words skip = {0};
  condition(e, n->a, 0, &skip);
  scoped_block(e, n->b->a);
  if (!n->c) {
    resolve_branches(e, &skip, here(e));
    return;
  }
  uint32_t done = jump(e);
  resolve_branches(e, &skip, here(e));
  if (n->c->kind == LUA_IF) {
    if_statement(e, n->c);
  } else {
    scoped_block(e, n->c->a);
  }
  patch(e, done, 0, here(e));
}

static void while_statement(Emit *e, LuaNode *n) {
  Loop loop;
  uint32_t start = here(e);
  mark_line(e, n->a->start);
  Words exits = {0};
  condition(e, n->a, 0, &exits);
  enter_loop(e, &loop);
  scoped_block(e, n->b->a);
  EMIT(e, JUMP, start);
  resolve_branches(e, &exits, here(e));
  leave_loop(e, &loop, here(e));
}

static void repeat_statement(Emit *e, LuaNode *n) {
  Loop loop;
  uint32_t start = here(e);
  enter_loop(e, &loop);
  enter_block(e);
  lower_block(e, n->b->a);
  mark_line(e, n->a->start);
  Words repeat = {0};
  condition(e, n->a, 0, &repeat);
  leave_block(e);
  resolve_branches(e, &repeat, start);
  leave_loop(e, &loop, here(e));
}

/* Numeric for bounds coerce through the ziran/lua module entry, a plain
   dynamic call with no guard and no fallback. The module names the
   offending part when a bound is not a number. */
static uint32_t for_number(Emit *e, LuaNode *n, uint32_t operand) {
  if (numeric_expression(e, n)) {
    return expression(e, n);
  }
  uint32_t value = expression(e, n);
  return TEMP(e, CALL, entry(e, LUA_LIB_FOR_NUMBER), value, number(e, operand));
}

/* Only a single local recurrence with no captured cells, side effects or
 * observable intervening stores may hand the rest of its loop to a trace. */
static uint32_t trace_reduction(Emit *e, LuaNode *loop, uint32_t counter,
                                uint32_t limit, uint32_t step) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  if (!lua->jit_step || !stmt || stmt->next || stmt->kind != LUA_ASSIGN ||
      stmt->a->next || stmt->a->kind != LUA_LOCAL || stmt->a->var->captured ||
      loop->vars->captured || stmt->a->var == loop->vars) {
    return UINT32_MAX;
  }
  LuaNode *rhs = stmt->list;
  if (!rhs || rhs->next || rhs->kind != LUA_BINARY || rhs->op < ZX_LUA_ADD ||
      rhs->op > ZX_LUA_DIV || rhs->a->kind != LUA_LOCAL || rhs->b->kind != LUA_LOCAL) {
    return UINT32_MAX;
  }
  LuaVar *acc = stmt->a->var;
  int reverse = rhs->a->var == loop->vars;
  if ((reverse ? rhs->b : rhs->a)->var != acc ||
      (reverse ? rhs->a : rhs->b)->var != loop->vars) {
    return UINT32_MAX;
  }
  uint32_t fn = TEMP(e, GLOBAL_GET, (uint32_t)lua->families[LUA_FAMILY_JIT]->index,
                     (uint32_t)lua->jit_step->slot);
  uint32_t site = number(e, (double)e->module->index * 4294967296.0 + loop->start);
  uint32_t op = number(e, rhs->op + (reverse ? 4 : 0));
  uint32_t result = TEMP(e, CALL, fn, site, op, acc->slot, counter, limit, step);
  uint32_t cold = EMIT(e, BRANCH, result, 0);
  move(e, acc->slot, TEMP(e, GET, result, number(e, 0)));
  uint32_t done = jump(e);
  patch(e, cold, 1, here(e));
  return done;
}

#include "range.h"

static void numeric_for(Emit *e, LuaNode *n) {
  uint32_t start = for_number(e, n->a, 0);
  uint32_t limit = for_number(e, n->b, 1);
  uint32_t step = n->c ? for_number(e, n->c, 2) : number(e, 1);
  uint32_t ranged = periodic_sum(e, n);
  if (ranged == UINT32_MAX) {
    ranged = method_range(e, n, start, limit);
  }
  if (ranged == UINT32_MAX) {
    ranged = checked_range(e, n, start, limit);
  }
  if (ranged == UINT32_MAX) {
    ranged = call_range(e, n, start, limit);
  }
  if (ranged == UINT32_MAX) {
    ranged = checked_rows(e, n, start, limit);
  }
  if (ranged == UINT32_MAX) {
    ranged = record_range(e, n, start, limit);
  }
  if (ranged == UINT32_MAX) {
    ranged = array_range(e, n, start, limit);
  }
  uint32_t counter = fresh(e);
  move(e, counter, start);
  Loop loop;
  uint32_t top, proceed;
  int negative = n->c && n->c->kind == LUA_UNARY && n->c->op == ZX_LUA_UNM;
  const LuaNode *literal = negative ? n->c->a : n->c;
  if (!literal || literal->kind == LUA_NUMBER) {
    /* The step is a literal, so its sign is known. */
    int up = !literal || (negative ? -literal->number : literal->number) > 0;
    top = here(e);
    proceed =
        TEMP(e, ARITH, up ? BINARY_LESS_EQUAL : BINARY_GREATER_EQUAL, counter, limit);
  } else {
    uint32_t ascending = TEMP(e, ARITH, BINARY_GREATER, step, number(e, 0));
    top = here(e);
    proceed = fresh(e);
    uint32_t descending = EMIT(e, BRANCH, ascending, 0);
    move(e, proceed, TEMP(e, ARITH, BINARY_LESS_EQUAL, counter, limit));
    uint32_t tested = jump(e);
    patch(e, descending, 1, here(e));
    move(e, proceed, TEMP(e, ARITH, BINARY_GREATER_EQUAL, counter, limit));
    patch(e, tested, 0, here(e));
  }
  uint32_t exit = EMIT(e, BRANCH, proceed, 0);
  uint32_t traced = trace_reduction(e, n, counter, limit, step);
  int numeric = numeric_expression(e, n->a) && numeric_expression(e, n->b) &&
                (!n->c || numeric_expression(e, n->c));
  enter_loop(e, &loop);
  if (numeric && !n->vars->captured && !assigns_binding(n->d, n->vars)) {
    loop.number = n->vars;
    if (may_call(e, n->d)) {
      loop.number = NULL;
    }
  }
  enter_block(e);
  uint32_t mark = e->registers;
  declare(e, n->vars, counter);
  lower_block(e, n->d->a);
  clear_registers(e, mark);
  leave_block(e);
  move(e, counter, TEMP(e, ARITH, BINARY_ADD, counter, step));
  EMIT(e, JUMP, top);
  patch(e, exit, 1, here(e));
  if (ranged != UINT32_MAX) {
    patch(e, ranged, 0, here(e));
  }
  if (traced != UINT32_MAX) {
    patch(e, traced, 0, here(e));
  }
  leave_loop(e, &loop, here(e));
}

static void generic_for(Emit *e, LuaNode *n) {
  uint32_t state[3];
  values(e, n->list, 3, state);
  count_rows(e, n, state[0]);
  uint32_t control = fresh(e);
  move(e, control, state[2]);
  Loop loop;
  uint32_t top = here(e);
  mark_line(e, n->start);
  /* The module keeps the other results until the loop variables have them,
     before anything else can run. It returns nil in one form only. */
  uint32_t first =
      TEMP(e, CALL, entry(e, LUA_LIB_LOOP_NEXT), state[0], state[1], control);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), first);
  uint32_t more = compare_numbers(e, ZX_LUA_NE, tag, number(e, ZX_VOID));
  uint32_t exit = EMIT(e, BRANCH, more, 0);
  move(e, control, first);
  enter_loop(e, &loop);
  enter_block(e);
  uint32_t mark = e->registers;
  uint32_t index = 0;
  for (LuaVar *var = n->vars; var; var = var->next, index++) {
    declare(e, var,
            index
                ? TEMP(e, CALL, entry(e, LUA_LIB_LOOP_VALUE), number(e, (double)index))
                : first);
  }
  lower_block(e, n->d->a);
  clear_registers(e, mark);
  leave_block(e);
  EMIT(e, JUMP, top);
  patch(e, exit, 1, here(e));
  leave_loop(e, &loop, here(e));
}

static void statement(Emit *e, LuaNode *n) {
  mark_line(e, n->start);
  switch (n->kind) {
  case LUA_LOCAL_STATEMENT:
    local_statement(e, n);
    break;
  case LUA_LOCAL_FUNCTION:
    local_function(e, n);
    break;
  case LUA_ASSIGN:
    assignment(e, n);
    break;
  case LUA_CALL_STATEMENT:
    if (n->a->kind == LUA_REQUIRE) {
      require_value(e, n->a, 1);
    } else {
      uint32_t mapped = channel_map(e, n->a);
      call(e, n->a, 0);
      if (mapped != UINT32_MAX) {
        patch(e, mapped, 0, here(e));
      }
    }
    break;
  case LUA_DO:
    scoped_block(e, n->a);
    break;
  case LUA_WHILE:
    while_statement(e, n);
    break;
  case LUA_REPEAT:
    repeat_statement(e, n);
    break;
  case LUA_IF:
    if_statement(e, n);
    break;
  case LUA_NUMERIC_FOR:
    numeric_for(e, n);
    break;
  case LUA_GENERIC_FOR:
    generic_for(e, n);
    break;
  case LUA_RETURN:
    return_statement(e, n);
    break;
  case LUA_BREAK:
    if (!e->loop) {
      error_at(e, n->start, "%s", "no loop to break");
    }
    push(e, &e->loop->breaks, jump(e));
    break;
  case LUA_GOTO: {
    Label *g = source_alloc(e->scratch, sizeof *g);
    *g = (Label){n->text, e->block, jump(e), n->start, e->gotos};
    e->gotos = g;
    break;
  }
  case LUA_LABEL: {
    for (Label *l = e->labels; l; l = l->next) {
      if (!strcmp(l->name, n->text) && l->block == e->block) {
        error_at(e, n->start, "label '%s' already defined", n->text);
      }
    }
    Label *l = source_alloc(e->scratch, sizeof *l);
    *l = (Label){n->text, e->block, here(e), n->start, e->labels};
    e->labels = l;
    break;
  }
  default:
    error_at(e, n->start, "%s", "unsupported Lua statement");
  }
}

static void lower_block(Emit *e, LuaNode *statements) {
  /* A statement keeps only its new, uncaptured locals, allocated before
     its temporaries. Reuse the rest, retaining the peak for the frame size
     and for the CLEAR that releases the block's roots on exit. */
  uint32_t peak = e->registers;
  for (LuaNode *n = statements; n; n = n->next) {
    uint32_t mark = e->registers;
    statement(e, n);
    if (e->registers > peak) {
      peak = e->registers;
    }
    if (peak > e->peak) {
      e->peak = peak;
    }
    e->registers = mark + kept_registers(n);
    if (e->registers < e->cell_end) {
      e->registers = e->cell_end;
    }
  }
  e->registers = peak;
}

/* Functions */

static void start_function(Emit *e, Frontend *f, SourceModule *m, LuaFunction *source,
                           int is_chunk, Arena *scratch) {
  *e = (Emit){.scratch = scratch,
              .frontend = f,
              .module = m,
              .source = source,
              .is_chunk = is_chunk};
  ZxProgram *p = &f->runtime->program;
  e->index = p->function_count++;
  p->functions = resize(p->functions, p->function_count, sizeof *p->functions);
  ZxFunction *fn = output(e);
  *fn = (ZxFunction){.name = frontend_name(f, source->name),
                     .module = (uint32_t)m->index,
                     .result = ZX_RESULT_PACK};
  e->block = -1;
  enter_block(e);
}

static void finish_function(Emit *e) {
  if (e->is_chunk && !e->runtime_chunk) {
    EMIT(e, RETURN, nil(e));
  } else {
    EMIT(e, RETURN, fixed_values(e, NULL, 0));
  }
  resolve_gotos(e);
  ZxFunction *fn = output(e);
  fn->registers = e->registers > e->peak ? e->registers : e->peak;
  fn->locals = e->locals;
  /* One extra capture: the environment cell every function shares. */
  fn->captures = (uint32_t)e->source->nupvalues + 1;
  /* The Emit is a stack object, so the function owns copies of its debug
     metadata. The scope record keeps the [line, position] header the debug
     library skips past; position stays 0 for the function entry scope. */
  if (e->debug_info.count) {
    fn->debug_info = resize(NULL, e->debug_info.count, sizeof *fn->debug_info);
    memcpy(fn->debug_info,
           e->debug_info.count < 8 ? e->debug_info.small : e->debug_info.data,
           e->debug_info.count * sizeof *fn->debug_info);
    fn->debug_info_count = (uint32_t)e->debug_info.count;
  }
  if (e->debug_locals.count) {
    fn->debug_scope = resize(NULL, e->debug_locals.count + 2, sizeof *fn->debug_scope);
    fn->debug_scope[0] = 0;
    fn->debug_scope[1] = 0;
    memcpy(fn->debug_scope + 2,
           e->debug_locals.count < 8 ? e->debug_locals.small : e->debug_locals.data,
           e->debug_locals.count * sizeof *fn->debug_scope);
    fn->debug_scope_len = (uint32_t)(e->debug_locals.count + 2);
  }
}

/* Varargs belong to the current function; a nested function has its own
 * list. Accepting arguments alone does not require a result-pack adapter. */
static int uses_varargs(const LuaNode *node) {
  for (; node; node = node->next) {
    if (node->kind == LUA_VARARG || uses_varargs(node->a) || uses_varargs(node->b) ||
        uses_varargs(node->c) || uses_varargs(node->d) || uses_varargs(node->list)) {
      return 1;
    }
  }
  return 0;
}

static void prologue(Emit *e) {
  uint32_t index = 0;
  for (LuaVar *param = e->source->params; param; param = param->next, index++) {
    uint32_t argument = TEMP(e, ARGUMENT, index);
    if (param->captured) {
      declare(e, param, argument);
    } else {
      param->slot = argument;
      debug_local(e, param);
    }
  }
  if (e->source->vararg && uses_varargs(e->source->body)) {
    uint32_t raw = TEMP(e, VARARGS, (uint32_t)e->source->nparams);
    e->varargs = TEMP(e, CALL, entry(e, LUA_LIB_PACK), raw);
  }
}

static uint32_t function_value(Emit *e, LuaFunction *function) {
  Emit child;
  start_function(&child, e->frontend, e->module, function, 0, e->scratch);
  child.lines = e->lines;
  child.line_count = e->line_count;
  function_debug_info(&child);
  prologue(&child);
  debug_event(&child, 0);
  lower_block(&child, function->body);
  finish_function(&child);
  Words args = {0};
  push(e, &args, child.index);
  /* ZX01 closure operands are cell references, not dynamic values. Keep
     their slots disjoint from every past and future debug-visible local. */
  if (e->registers < e->peak) {
    e->registers = e->peak;
  }
  for (LuaUpvalue *u = function->upvalues; u; u = u->next) {
    push(e, &args,
         u->from_parent_local ? TEMP(e, CELL_LOCAL, u->var->slot)
                              : TEMP(e, CELL_CAPTURE, (uint32_t)u->parent_index));
  }
  /* The child receives its own environment cell seeded from the defining
     function's current environment, so setfenv on either diverges after
     creation just like Lua 5.1 environments do. */
  uint32_t environment = TEMP(e, CAPTURE_GET, environment_capture(e));
  uint32_t cell = e->locals++;
  EMIT(e, LOCAL_NEW, cell, environment);
  push(e, &args, TEMP(e, CELL_LOCAL, cell));
  e->cell_end = e->registers;
  uint32_t closure = temporary(e, ZX_OP_CLOSURE, args.data, args.count);
  if (((LuaModule *)e->module->lua)->dumpable) {
    size_t length;
    char *bytes = lua_dump_tokens(&e->module->source, function, &length);
    uint32_t key = string(e, LUA_DUMP_KEY, sizeof LUA_DUMP_KEY - 1);
    uint32_t value = string(e, bytes, length);
    free(bytes);
    EMIT(e, SET, closure, key, value);
  }
  return closure;
}

/* The globals of this program, with every library the file names in them.
   PROVIDED is the environment that existed before, or nil. */
static void open_environment(Emit *e, uint32_t provided) {
  LuaModule *lua = e->module->lua;
  if (lua->closed_environment) {
    /* Without globals, calls, functions or string indexing, nothing can
     * observe an environment. Do not root the general table constructor. */
    e->environment = lua->needs_string
                         ? TEMP(e, CALL, entry(e, LUA_LIB_TABLE), number(e, 0))
                         : nil(e);
  } else {
    uint32_t base = (uint32_t)lua->families[LUA_FAMILY_BASE]->index;
    e->environment =
        TEMP(e, CALL, TEMP(e, GLOBAL_GET, base, (uint32_t)lua->bootstrap->slot));
    uint32_t install = TEMP(e, GLOBAL_GET, base, (uint32_t)lua->install->slot);
    for (size_t k = 0; k < lua->install_count; k++) {
      const char *name = lua->install_names[k];
      uint32_t function = TEMP(e, GLOBAL_GET, base, (uint32_t)lua->installs[k]->slot);
      TEMP(e, CALL, install, e->environment, string(e, name, strlen(name)), function);
    }
  }
  /* The ziran/lua module owns the math library: each chunk binds the family
     through its export, passing its environment and the pre-open capture.
     Provided environments reuse verbatim (no binding), the first setup binds
     math once and records package.loaded, and no later chunk re-binds after
     user deletions. Dynamic global access retains the facility even without
     a direct math reference. The facility name stays
     frontend-owned and resolves through generic module export handling. */
  if (lua->needs_math) {
    TEMP(e, CALL, named_entry(e), e->environment, provided);
  }
  /* Each standard library family the frontend linked for this module binds
     itself the same way: once per state, never into a provided
     environment, recording package.loaded. */
  for (size_t k = 0; k < LUA_FAMILY_COUNT; k++) {
    if (lua->families[k] && lua->family_opens[k]) {
      uint32_t open = TEMP(e, GLOBAL_GET, (uint32_t)lua->families[k]->index,
                           (uint32_t)lua->family_opens[k]->slot);
      TEMP(e, CALL, open, e->environment, provided);
      if (lua->family_install[k] && lua->family_count[k]) {
        uint32_t install = TEMP(e, GLOBAL_GET, (uint32_t)lua->families[k]->index,
                                (uint32_t)lua->family_install[k]->slot);
        for (size_t n = 0; n < lua->family_count[k]; n++) {
          const char *name = lua->family_names[k][n];
          uint32_t function = TEMP(e, GLOBAL_GET, (uint32_t)lua->families[k]->index,
                                   (uint32_t)lua->family_members[k][n]->slot);
          TEMP(e, CALL, install, e->environment, provided,
               string(e, name, strlen(name)), function);
        }
      }
    }
  }
  /* Host modules call these ziran/lua exports by name: reading each slot
     keeps it in the image. */
  for (size_t k = 0; k < lua->kept_count; k++) {
    TEMP(e, GLOBAL_GET, (uint32_t)lua->kept_modules[k]->index,
         (uint32_t)lua->kept[k]->slot);
  }
}

/* A global X provided by a module whose native.json has "lua": {"global":
   "X", "open": ..., "run": ...} is opened before the chunk runs; the entry
   module calls its run function after its chunk. */
static void global_modules(Emit *e, LuaModule *lua, int after) {
  for (size_t i = 0; i < lua->global_count; i++) {
    LuaGlobal *global = &lua->globals[i];
    const char *function = after ? global->run : global->open;
    if (!function) {
      continue;
    }
    uint32_t fn = TEMP(e, NATIVE, name_index(e, function));
    if (after) {
      TEMP(e, CALL, fn);
    } else {
      TEMP(e, CALL, fn, e->environment);
    }
  }
}

/* The file's main chunk. It gets its environment from the cell it captures.
   With LOADED it returns its results like any function; otherwise it opens the
   environment, when the cell is empty, and stores the module's value. */
static uint32_t lower_chunk(Frontend *f, SourceModule *m, int loaded, Arena *scratch,
                            const size_t *lines, size_t line_count) {
  LuaModule *lua = m->lua;
  Emit e;
  start_function(&e, f, m, lua->chunk, 1, scratch);
  e.runtime_chunk = loaded;
  e.lines = lines;
  e.line_count = line_count;
  function_debug_info(&e);
  int direct = lua->scalar_output && !lua->loadable && !loaded;
  if (direct) {
    /* The whole-root proof excludes every environment observer, closure,
     * return and host entry point. This chunk is already an ordinary module
     * initializer: it needs no environment cell or calling adapter. */
    e.environment = nil(&e);
  } else {
    uint32_t provided = TEMP(&e, CAPTURE_GET, 0);
    if (loaded) {
      e.environment = provided;
    } else {
      open_environment(&e, provided);
    }
    EMIT(&e, GLOBAL_SET, (uint32_t)m->index, MODULE_ENVIRONMENT, e.environment);
    EMIT(&e, CAPTURE_SET, 0, e.environment);
    if (!loaded) {
      global_modules(&e, lua, 0);
    }
  }
  prologue(&e);
  for (LuaNode *n = lua->chunk->body; n; n = n->next) {
    uint32_t mark = e.registers;
    statement(&e, n);
    clear_registers(&e, mark + kept_registers(n));
  }
  if (f->entry == m && !loaded && !direct) {
    global_modules(&e, lua, 1);
  }
  finish_function(&e);
  if (direct) {
    output(&e)->captures = 0;
    output(&e)->result = ZX_VOID;
  }
  return e.index;
}

/* A closure of the chunk with the environment in register ENVIRONMENT. */
static uint32_t chunk_closure(Emit *e, uint32_t chunk, uint32_t environment) {
  EMIT(e, LOCAL_NEW, 0, environment);
  uint32_t cell = TEMP(e, CELL_LOCAL, 0);
  return TEMP(e, CLOSURE, chunk, cell);
}

static uint32_t finish_adapter(Emit *e, uint32_t result, uint32_t type) {
  EMIT(e, RETURN, result);
  ZxFunction *fn = output(e);
  fn->captures = 0;
  fn->registers = e->registers;
  fn->locals = 1;
  fn->result = type;
  return e->index;
}

void lua_lower(Frontend *f, SourceModule *m, int runtime_chunk) {
  LuaModule *lua = m->lua;
  ZxProgram *p = &f->runtime->program;
  /* Dynamic load can abandon nested emitters on a syntax error. Its caller
     releases the frontend arena on both success and failure. For a static
     build release temporary storage as soon as the module is lowered. */
  Arena scratch = {0};
  Arena *arena = runtime_chunk ? &f->arena : &scratch;
  /* Debug records need source line numbers: index every line start. */
  size_t count = 1;
  for (size_t i = 0; i < m->source.length; i++) {
    count += m->source.text[i] == '\n';
  }
  size_t *lines = source_alloc(arena, count * sizeof *lines);
  lines[0] = 0;
  size_t at = 1;
  for (size_t i = 0; i < m->source.length; i++) {
    if (m->source.text[i] == '\n') {
      lines[at++] = i + 1;
    }
  }
  p->modules[m->index].slots = MODULE_SLOTS;
  uint32_t run = 0, load = 0;
  if (!lua->loadable) {
    run = lower_chunk(f, m, runtime_chunk, arena, lines, count);
  }
  if (lua->loadable) {
    load = lower_chunk(f, m, 1, arena, lines, count);
  }
  ZxModule *module = &p->modules[m->index];
  module->init = run;
  module->exports = resize(NULL, 1, sizeof *module->exports);
  module->exports[0] =
      (ZxExport){frontend_name(f, "default"), MODULE_RESULT, 255, UINT32_MAX};
  module->export_count = 1;
  if (!runtime_chunk && !(lua->scalar_output && !lua->loadable)) {
    uint32_t make = 0;
    if (lua->loadable) {
      /* environment -> a new main chunk, for each load of the file */
      Emit factory;
      start_function(&factory, f, m, lua->chunk, 1, &scratch);
      uint32_t environment = TEMP(&factory, ARGUMENT, 0);
      make = finish_adapter(&factory, chunk_closure(&factory, load, environment),
                            ZX_RESULT_PACK);
    }
    /* Every module initializer has an ordinary zero-capture entry. The
       frontend explicitly allocates the Lua chunk's environment cell. */
    Emit init;
    start_function(&init, f, m, lua->chunk, 1, &scratch);
    uint32_t empty = nil(&init);
    if (lua->loadable) {
      open_environment(&init, empty);
      uint32_t key = chunk_key(&init, &m->source);
      TEMP(&init, CALL, entry(&init, LUA_LIB_CHUNK_ADD), key,
           TEMP(&init, CLOSURE, make));
      if (!m->file_only) {
        /* The program also runs the file: call the same chunk once. */
        global_modules(&init, lua, 0);
        uint32_t chunk = chunk_closure(&init, load, init.environment);
        /* No arguments and one result, as after a tail call. */
        uint32_t value = TEMP(&init, CALL, entry(&init, LUA_LIB_CALL_FIXED),
                              number(&init, 0), chunk, empty, empty, empty, empty);
        EMIT(&init, GLOBAL_SET, (uint32_t)m->index, MODULE_RESULT, value);
        if (f->entry == m) {
          global_modules(&init, lua, 1);
        }
      }
    } else {
      TEMP(&init, CALL, chunk_closure(&init, run, empty));
    }
    uint32_t index = finish_adapter(&init, empty, ZX_VOID);
    p->modules[m->index].init = index;
  }
  source_free(&scratch);
}
