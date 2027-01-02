#include "../core/language.h"
#include "../../elements.h"
#include "emit.h"
#include "regexp.h"
#include "regexp_install.h"
#include "parents.h"
#include "../../zx/heap.h"
#include "../../zx/opcodes.h"
#include "../../zx/ops01.h"
#include "../core/frontend.h"
#include "../core/methods.h"
#include "../core/numeric.h"
#include "../core/regexp.h"
#include "../driver/web/resource_mime.h"
#include "../frontends/c99/c99.h"
#include "../semantics/binding/namespace.h"
#include "../core/tree.h"
#include "../semantics/checking/check.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t *data;
  size_t count, capacity;
} Words;
typedef struct Location Location;

struct Location {
  Symbol *symbol;
  uint32_t slot;
  Location *next, *bucket_next;
  Symbol *ready; /* Shared by the declaration and closures that can run early. */
  int pending;   /* Initialization does not yet dominate subsequent accesses. */
};

typedef struct {
  Location *first, *last, **buckets;
  size_t count, capacity;
} Locations;

typedef struct Loop Loop;

typedef struct {
  uint32_t *labels;
  Words jumps;
} GeneratorDispatch;

struct Loop {
  Loop *parent;
  Words breaks, continues;
  GeneratorDispatch *dispatch;
  const char *label;
  int tries, is_switch, label_only;
};
typedef struct Function Function;

struct Function {
  CodeBuffer code;
  Frontend *frontend;
  SourceModule *module;
  Function *parent;
  Node *function; /* The source function or method this frame lowers. */
  uint32_t index, registers, locals, ncaptures;
  Locations bindings, captures;
  Loop *loop;
  Symbol *generator;
  Symbol *realm; /* The global object of the realm that this function makes. */
  int isolated;  /* Runs in a realm of its own, as the functions in it do. */
  int tries;
  SourceModule *lua_library;
  Node *pending;  /* First parameter whose default has not been evaluated. */
  uint32_t entry; /* Where a tail call to itself goes on, plus one: see tail_call.h. */
};

static ZxFunction *output(Function *f) {
  return &f->frontend->runtime->program.functions[f->index];
}

static void *resize(void *p, size_t count, size_t size) {
  if (count > SIZE_MAX / size) {
    zx_error("source size overflow");
  }
  p = realloc(p, count * size);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

static void push(Words *v, uint32_t x) {
  if (v->count == v->capacity) {
    v->capacity = v->capacity ? v->capacity * 2 : 8;
    v->data = resize(v->data, v->capacity, sizeof *v->data);
  }
  v->data[v->count++] = x;
}

static uint32_t emit_words(Function *f, uint32_t op, const uint32_t *args,
                           size_t count) {
  return append_instruction(&f->code, output(f), op, args, count, 0, 0);
}

#define EMIT(f, op, ...)                                                               \
  emit_words(f, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                 \
             sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t temporary(Function *f, uint32_t op, const uint32_t *args,
                          size_t count) {
  uint32_t reg = f->registers++;
  append_instruction(&f->code, output(f), op, args, count, 1, reg);
  return reg;
}

#define TEMP(f, op, ...)                                                               \
  temporary(f, ZX_OP_##op, (uint32_t[]){__VA_ARGS__},                                  \
            sizeof((uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static uint32_t undefined(Function *f) {
  return temporary(f, ZX_OP_UNDEFINED, NULL, 0);
}

static uint32_t number(Function *f, double n) {
  uint32_t words[2];
  number_words(n, words);
  return TEMP(f, NUMBER, words[0], words[1]);
}

static uint32_t string(Function *f, const char *s) {
  return TEMP(f, STRING, frontend_name(f->frontend, s));
}

static uint32_t expression(Function *, Node *);
static uint32_t expression_value(Function *, Node *);
static void code_at(Function *, const Node *);
static uint32_t resource_import(Function *, Node *);
static void statement(Function *, Node *, int);
static void block(Function *, Node *, int);
static void statement_list(Function *, Node *, int);

/* try/catch/finally protocol arrays: [tag, value, mark]. */
#define ZX_TRY_MARK_NUMBER 2052674642.0 /* 0x7A595452 */

static uint32_t protocol(Function *f, int tag, uint32_t value) {
  uint32_t items[3] = {number(f, tag), value, number(f, ZX_TRY_MARK_NUMBER)};
  return temporary(f, ZX_OP_ARRAY, items, 3);
}

static int chain_member(Node *n) {
  return n && (n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL ||
               n->kind == N_NON_NULL || n->kind == N_CAST);
}

static Node *chain_base(Node *n) {
  return n->kind == N_CALL && (n->flags & F_PRIVATE_RECEIVER) ? n->items : n->a;
}

static int chain_optional(Node *n) {
  for (; chain_member(n); n = chain_base(n)) {
    if (n->flags & F_OPTIONAL) {
      return 1;
    }
  }
  return 0;
}

/* Whether VALUE is null or undefined, by identity: no language's rules for
 * equality take part. */
static int function_mode(Function *);

static uint32_t is_nothing(Function *f, uint32_t value) {
  uint32_t null = temporary(f, ZX_OP_NULL, NULL, 0),
           result = TEMP(f, ARITH, 6, value, null);
  uint32_t other = EMIT(f, BRANCH, result, 0), end = EMIT(f, JUMP, 0);
  output(f)->code[other].args[1] = output(f)->length;
  uint32_t absent = undefined(f);
  EMIT(f, MOVE, result, TEMP(f, ARITH, 6, value, absent));
  output(f)->code[end].args[0] = output(f)->length;
  return result;
}

typedef struct {
  uint32_t out;
  Words jumps;
  Node *deletion;
} Chain;

/* Jumps to the chain end when base is null or undefined. */
static void chain_guard(Function *f, uint32_t base, Chain *chain) {
  uint32_t null = temporary(f, ZX_OP_NULL, NULL, 0), a = TEMP(f, ARITH, 6, base, null);
  uint32_t first = EMIT(f, BRANCH, a, 0);
  /* Fallthrough: base is null. */
  EMIT(f, MOVE, chain->out, chain->deletion ? TEMP(f, BOOLEAN, 1) : undefined(f));
  push(&chain->jumps, EMIT(f, JUMP, 0));
  output(f)->code[first].args[1] = output(f)->length;
  /* Base is not null; check undefined. */
  uint32_t absent = undefined(f), b = TEMP(f, ARITH, 6, base, absent);
  uint32_t second = EMIT(f, BRANCH, b, 0);
  /* Fallthrough: base is undefined. */
  EMIT(f, MOVE, chain->out, chain->deletion ? TEMP(f, BOOLEAN, 1) : undefined(f));
  push(&chain->jumps, EMIT(f, JUMP, 0));
  output(f)->code[second].args[1] = output(f)->length;
}

/* The classes that Temporal and Intl hold, and Temporal's instances. */
static int library_class(Type *type) {
  return type && type->library_name &&
         (!strcmp(type->library_name, "WebIDL") ||
          !strncmp(type->library_name, "Temporal.", 9) ||
          !strncmp(type->library_name, "Intl.", 5));
}

/* A nullable array loses its single ZX tag. A method read through a union,
 * computed key or optional call still needs the original array as `this`. */
static int receiver_method_owner(Type *owner) {
  if (owner->kind == TYPE_UNION) {
    return receiver_method_owner(owner->element) ||
           receiver_method_owner(owner->result);
  }
  return owner->kind == ZX_ARRAY || owner->kind == TYPE_PROMISE ||
         zx_buffer_or_data_view(owner->numeric_view) || library_class(owner);
}

/* Generic alternatives retain their own signature until call inference. */
static int method_receiver(Type *method) {
  if (method->kind == TYPE_UNION) {
    return method_receiver(method->element) || method_receiver(method->result);
  }
  return method->receiver || method->implicit_receiver || method->kind == TYPE_ANY;
}

static Symbol *namespace_export(Node *);

/* A dynamic JavaScript property can be a host method or a function using
 * `this`, even when its inferred type has no receiver. A declared type does not
 * tell either whether the function behind it uses `this`; only an export of a
 * module never does. Evaluate the object and key once, then the arguments,
 * keeping `this` out of the argument list. */
static int needs_receiver(Function *f, Node *call) {
  if (frontend_javascript(f->module)) {
    return 1;
  }
  if (call->a->kind != N_GET || !namespace_export(call->a)) {
    return 1;
  }
  Type *method = frontend_infer(f->frontend, call->scope, call->a);
  Type *owner = frontend_infer(f->frontend, call->scope, call->a->a);
  method = frontend_call_signatures(f->frontend, call, method);
  return method_receiver(method) || receiver_method_owner(owner);
}

/* Whether CALL calls an export through the object of its module without needing that
 * object. NAME becomes the export's own name. */
static int called_export(Function *f, Node *call, Node *name) {
  Node *alias = call->flags & F_CONSTRUCT ? NULL : frontend_module_member(call->a);
  if (!alias || (!frontend_ignores_receiver(frontend_resolve(alias->symbol)) &&
                 needs_receiver(f, call))) {
    return 0;
  }
  *name = *alias;
  name->scope = call->a->scope;
  name->start = call->a->start;
  name->end = call->a->end;
  name->next = NULL;
  return 1;
}

/* SuperProperty retains the method's receiver independently of the object
 * where lookup begins. Evaluate the key expression before GetSuperBase,
 * and leave its conversion to a property key until after that lookup. */
/* GetSuperBase may be null. Property access through it is a TypeError
 * before the strict object operation sees a non-object. */
static void require_super(Function *f, uint32_t base) {
  uint32_t missing = is_nothing(f, base);
  uint32_t present = EMIT(f, BRANCH, missing, 0);
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW, TEMP(f, CALL, error, string(f, "super base is null")));
  output(f)->code[present].args[1] = output(f)->length;
}

static uint32_t super_parent(Function *f, Node *member) {
  uint32_t home = expression(f, member->c);
  uint32_t prototype = TEMP(f, BUILTIN, ZX_BUILTIN_GET_PROTOTYPE_OF);
  return TEMP(f, CALL, prototype, home);
}

static uint32_t super_base(Function *f, Node *member) {
  uint32_t base = super_parent(f, member);
  require_super(f, base);
  return base;
}

static uint32_t property_key(Function *, uint32_t);

/* Strict object operations take property keys only. */
static uint32_t member_key(Function *f, Node *member, uint32_t key) {
  return member->kind == N_GET || (member->b && member->b->kind == N_STRING)
             ? key
             : property_key(f, key);
}

static uint32_t constructor_value(Function *f, Symbol *ctor, uint32_t value) {
  if (ctor && ctor->declaration && ctor->declaration->kind == N_GET &&
      (ctor->declaration->flags & (F_GENERATOR | F_ASYNC | F_CONSTRUCT))) {
    /* Keep overrides observable. Only the intrinsic constructor itself is
     * provided by the module's compiled factory. */
    uint32_t pair = TEMP(f, GLOBAL_GET, ctor->module->index, ctor->slot);
    uint32_t original = TEMP(f, GET, pair, number(f, 0));
    uint32_t intrinsic = TEMP(f, ARITH, 6, original, value);
    uint32_t changed = EMIT(f, BRANCH, intrinsic, 0);
    EMIT(f, MOVE, value, TEMP(f, GET, pair, number(f, 1)));
    output(f)->code[changed].args[1] = output(f)->length;
  }
  return value;
}

static Node *private_lookup(Node *member) {
  return member->kind == N_GET && (member->flags & F_PRIVATE_RECEIVER)
             ? (member->c ? member->c : member->b)
             : NULL;
}

/* A read of a member or element whose type comes from a declaration is a
 * typed value: the checker proved the shape, so the read is followed by an
 * unbox of the declared type, and a value that violates the declaration
 * fails cleanly at run time. Inferred types (index signatures, record
 * value types, optional members) stay dynamic: TypeScript reports those
 * without undefined even when the read misses. */
static int signature_kind(Type *type);
static uint32_t reserve_function(Frontend *frontend);

static Type *declared_member(Node *member) {
  /* An indexed read on a declared array stays dynamic: TypeScript's
     noUncheckedIndexedAccess is off, so the element type lies about
     out-of-range reads, which return undefined. */
  if (member->kind != N_GET || (member->flags & F_OPTIONAL)) {
    return NULL;
  }
  Type *type = NULL;
  int optional = 0;
  if (member->symbol && member->symbol->declaration &&
      member->symbol->declaration->annotation && member->symbol->type) {
    type = member->symbol->type;
    optional = member->symbol->optional;
  }
  if (!type && member->text) {
    /* A plain interface read resolves through the receiver's declared
       shape: the field list carries each member's declaration. */
    Type *shape = member->a ? member->a->type : NULL;
    if (shape && shape->kind == ZX_OBJECT && shape->properties) {
      for (Symbol *field = shape->properties; field; field = field->next) {
        if (!strcmp(field->name, member->text)) {
          if (field->declaration && field->declaration->annotation && field->type) {
            type = field->type;
            optional = field->optional;
          }
          break;
        }
      }
    }
  }
  /* An object of another type can stand where the checker saw this one. */
  int other =
      type && member->loose && signature_kind(member->type) != signature_kind(type);
  /* Optionality lives on the field's symbol, not on its type; a declared
     optional read may legally miss, so it stays dynamic. */
  return type && !type->optional && !optional && !other ? type : NULL;
}

static uint32_t declared_read(Function *f, Node *member, uint32_t value) {
  Type *type = frontend_javascript(f->module) ? NULL : declared_member(member);
  int kind = type ? signature_kind(type) : TYPE_UNKNOWN;
  if (kind == ZX_NUMBER) {
    return TEMP(f, TYPED_UNBOX, ZX01_F64, value);
  }
  return kind == ZX_BOOLEAN ? TEMP(f, TYPED_UNBOX, ZX01_BOOL, value) : value;
}

static unsigned mark_writes(Node *);

/* Modules loaded after operand analysis first reach this step in lowering. */
static void mark_module_writes(SourceModule *m) {
  if (!m->writes_marked && m->tree) {
    mark_writes(m->tree);
    m->writes_marked = 1;
  }
}

#include "operand_kinds.h"

/* The function of the ECMAScript modules with the rule's operation. */
static uint32_t rule_function(Function *f, OperandRule rule) {
  SourceModule *module = rule.rules == RULES_OPERANDS ? f->frontend->operand_rules
                                                      : f->frontend->operator_rules;
  int index = module ? c99_function_index(module->c99, rule.name) : -1;
  if (index < 0) {
    source_error(&f->module->source, 0, "no linked ECMAScript operator '%s'",
                 rule.name);
  }
  return (uint32_t)index;
}

static OperandRule operator_rule(Function *f, Node *n) {
  return ecmascript_operators(f->module) ? node_rule(f->module, n) : (OperandRule){0};
}

/* Whether VALUE, which N gives, == null in ECMAScript, which document.all is too. The
 * names that a generator makes for itself look for a missing method. */
static uint32_t equals_nothing(Function *f, const Node *n, uint32_t value) {
  uint32_t result = is_nothing(f, value);
  if (f->frontend->document_all && ecmascript_operators(f->module) &&
      (n->kind != N_NAME || *n->text != '#')) {
    uint32_t end = EMIT(f, BRANCH, TEMP(f, UNARY, 0, result), 0);
    uint32_t type = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), value);
    EMIT(f, MOVE, result, TEMP(f, ARITH, 6, type, string(f, "undefined")));
    output(f)->code[end].args[1] = output(f)->length;
  }
  return result;
}

/* `typeof value === 'number'` and the like, where one storage tag has that name. The
 * tag is compared, so the program makes and compares no text. Zero for other tests. */
static uint32_t typeof_test(Function *f, Node *n) {
  static const struct {
    const char *name;
    int tag;
  } tags[] = {{"number", ZX_NUMBER},
              {"boolean", ZX_BOOLEAN},
              {"string", ZX_STRING},
              {"function", ZX_FUNCTION}};

  int same = !strcmp(n->text, "===") || !strcmp(n->text, "==");
  if ((!same && strcmp(n->text, "!==") && strcmp(n->text, "!=")) ||
      n->a->kind != N_UNARY || strcmp(n->a->text, "typeof") || n->b->kind != N_STRING) {
    return 0;
  }
  int tag = 0;
  for (size_t i = 0; i < sizeof tags / sizeof *tags; i++) {
    if (!strcmp(n->b->text, tags[i].name)) {
      tag = tags[i].tag;
    }
  }
  if (!tag) {
    return 0;
  }
  uint32_t type = expression(f, n->a);
  ZxFunction *out = output(f);
  ZxInstruction *call = out->code + out->length - 1, *builtin = call - 1;
  int asked = out->length > 1 && call->op == ZX_OP_CALL && call->count == 3 &&
              call->args[0] == type && builtin->op == ZX_OP_BUILTIN &&
              builtin->args[0] == call->args[1] &&
              builtin->args[1] == ZX_BUILTIN_TYPE_NAME;
  if (asked) {
    builtin->args[1] = ZX_BUILTIN_VALUE_TYPE;
  }
  return TEMP(f, ARITH, same ? 6 : 7, type,
              asked ? number(f, tag) : string(f, n->b->text));
}

/* The operator ID of N on two values. */
static uint32_t binary_value(Function *f, Node *n, int id, uint32_t a, uint32_t b) {
  OperandRule rule = operator_rule(f, n);
  if (id > 18) {
    uint32_t same;
    if (rule.rules) {
      same = TEMP(f, CALL, TEMP(f, CLOSURE, rule_function(f, rule)), a, b);
    } else if (expression_kinds(f->module, n->a) == K_NOTHING) {
      same = equals_nothing(f, n->b, b);
    } else if (expression_kinds(f->module, n->b) == K_NOTHING) {
      same = equals_nothing(f, n->a, a);
    } else {
      return TEMP(f, ARITH, id == 19 ? 6 : 7, a, b);
    }
    return id == 19 ? same : TEMP(f, UNARY, 0, same);
  }
  if (!id && !rule.rules && ecmascript_operators(f->module)) {
    unsigned x = operand_kinds(f->module, n, n->a);
    unsigned y = expression_kinds(f->module, n->b);
    if (x != y) {
      uint32_t text = TEMP(f, BUILTIN, ZX_BUILTIN_STRING);
      uint32_t converted = TEMP(f, CALL, text, x == K_STRING ? b : a);
      return x == K_STRING ? TEMP(f, ARITH, 0, a, converted)
                           : TEMP(f, ARITH, 0, converted, b);
    }
  }
  if (id == 5 && rule.rules &&
      !(f->module->language && f->module->language->ieee_power)) {
    /* The runner's own power is IEEE 754's, as in Python. ECMAScript's differs for
       a base of 1. */
    return TEMP(f, CALL, TEMP(f, CLOSURE, rule_function(f, rule)), a, b);
  }
  return rule.rules ? TEMP(f, ARITH, (uint32_t)id, a, b, rule_function(f, rule))
                    : TEMP(f, ARITH, (uint32_t)id, a, b);
}

/* Mixed-language table access calls the explicit compatibility module.
   The runner never identifies or coerces Lua values. */
static uint32_t lua_bridge(Function *f, const char *name) {
  Symbol *entry = frontend_find(f->lua_library->scope, name, 0);
  if (!entry) {
    source_error(&f->module->source, 0, "Lua compatibility module has no %s", name);
  }
  return TEMP(f, GLOBAL_GET, f->lua_library->index, entry->slot);
}

static uint32_t property_read(Function *f, uint32_t object, uint32_t key, int has) {
  uint32_t ordinary = 0, done = 0, result = 0;
  if (f->lua_library) {
    uint32_t table = TEMP(f, CALL, lua_bridge(f, "foreign_table"), object);
    ordinary = EMIT(f, BRANCH, table, 0);
    result =
        TEMP(f, CALL, lua_bridge(f, has ? "foreign_has" : "foreign_get"), object, key);
    done = EMIT(f, JUMP, 0);
    output(f)->code[ordinary].args[1] = output(f)->length;
  }
  uint32_t value;
  if (has) {
    uint32_t found =
        TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_HAS), object, key);
    value = TEMP(f, UNARY, 0, TEMP(f, UNARY, 0, found));
  } else {
    value = TEMP(f, GET, object, key);
  }
  if (!f->lua_library) {
    return value;
  }
  EMIT(f, MOVE, result, value);
  output(f)->code[done].args[0] = output(f)->length;
  return result;
}

/* VALUE where an ordinary list is needed: its methods, a loop or a spread. The
 * module turns a table's sequence into an array and returns the rest as it is. */
static uint32_t list_value(Function *f, uint32_t value) {
  return f->lua_library ? TEMP(f, CALL, lua_bridge(f, "foreign_list"), value) : value;
}

/* The arguments of a call, each followed by whether it is a list of them. */
static void spread_operands(Function *f, Node *call, Words *pairs) {
  for (Node *a = call->items; a; a = a->next) {
    int spread = (a->flags & F_SPREAD) != 0;
    push(pairs, spread ? list_value(f, expression(f, a->a)) : expression(f, a));
    push(pairs, TEMP(f, BOOLEAN, spread));
  }
}

static void property_write(Function *f, uint32_t object, uint32_t key, uint32_t value) {
  if (!f->lua_library) {
    EMIT(f, SET, object, key, value);
    return;
  }
  uint32_t table = TEMP(f, CALL, lua_bridge(f, "foreign_table"), object);
  uint32_t ordinary = EMIT(f, BRANCH, table, 0);
  TEMP(f, CALL, lua_bridge(f, "foreign_set"), object, key, value);
  uint32_t done = EMIT(f, JUMP, 0);
  output(f)->code[ordinary].args[1] = output(f)->length;
  EMIT(f, SET, object, key, value);
  output(f)->code[done].args[0] = output(f)->length;
}

static void note_member(Function *, Node *);
static void demand_prototype(Function *, int);
static void note_prototype_call(Function *, Node *);
static void note_prototype_read(Function *, Node *);
static void note_conversion(Function *, Node *);
static int converting_operator(const char *);

/* VALUE is a member that no list, text or number can have. */
static void note_own_read(Function *f, uint32_t value) {
  Frontend *front = f->frontend;
  if (front->own_read_count == front->own_read_capacity) {
    front->own_read_capacity =
        front->own_read_capacity ? front->own_read_capacity * 2 : 64;
    front->own_reads =
        resize(front->own_reads, front->own_read_capacity, sizeof *front->own_reads);
  }
  front->own_reads[front->own_read_count++] = (struct OwnRead){f->index, value};
}

static void note_own_member(Function *f, Node *member, uint32_t value) {
  if (member->kind == N_GET && !f->lua_library && !private_lookup(member) &&
      check_own_member(f->frontend,
                       frontend_infer(f->frontend, member->a->scope, member->a),
                       member->text)) {
    note_own_read(f, value);
  }
}

/* The slot lookup has checked the private brand. Unlike an ordinary property,
 * reading a private accessor without a getter throws before arguments or a
 * compound assignment's right operand are evaluated. */
static uint32_t accessor_read(Function *f, Node *member, uint32_t base, uint32_t key,
                              uint32_t receiver) {
  if (private_lookup(member) && (member->flags & F_PRIVATE_NO_GETTER)) {
    uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
    EMIT(f, THROW, TEMP(f, CALL, error, string(f, "Private accessor has no getter")));
    return undefined(f);
  }
  uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_GET);
  return TEMP(f, CALL, get, base, member_key(f, member, key), receiver);
}

static uint32_t member_read(Function *f, Node *member, uint32_t receiver) {
  note_member(f, member);
  note_prototype_read(f, member);
  uint32_t key =
      member->kind == N_GET ? string(f, member->text) : expression(f, member->b);
  Node *lookup = private_lookup(member);
  uint32_t base = lookup ? TEMP(f, CALL, expression(f, lookup), receiver) : receiver;
  if (member->c) {
    if (!lookup) {
      base = super_base(f, member);
    }
    return accessor_read(f, member, base, key, receiver);
  }
  uint32_t value = property_read(f, base, key, 0);
  note_own_member(f, member, value);
  return constructor_value(f, member->symbol, declared_read(f, member, value));
}

/* Whether evaluating N leaves every method where it is, so that the method can
 * be read after it. */
static int keeps_methods(Node *n) {
  if (!n) {
    return 1;
  }
  switch (n->kind) {
  case N_NAME:
  case N_NUMBER:
  case N_STRING:
  case N_BOOL:
  case N_NULL:
  case N_UNDEFINED:
    return 1;
  case N_FUNCTION:
    return !(n->flags & F_CLASS);
  case N_CAST:
  case N_NON_NULL:
    return keeps_methods(n->a);
  case N_GET:
    return !n->c && !private_lookup(n) && keeps_methods(n->a);
  case N_UNARY:
    return n->text[0] != '[' && strcmp(n->text, "++") && strcmp(n->text, "--") &&
           strcmp(n->text, "delete") && keeps_methods(n->a);
  case N_BINARY:
    return !parse_assignment_operator(n->text) && keeps_methods(n->a) &&
           keeps_methods(n->b);
  case N_CONDITIONAL:
    return keeps_methods(n->a) && keeps_methods(n->b) && keeps_methods(n->c);
  case N_ARRAY:
    for (Node *item = n->items; item; item = item->next) {
      if ((item->flags & F_SPREAD) || !keeps_methods(item)) {
        return 0;
      }
    }
    return 1;
  }
  return 0;
}

/* Whether nothing can replace a method or a class of the module. */
static int fixed_methods(const SourceModule *m) {
  return m->language && m->language->fixed_methods;
}

/* One instruction reads and calls an ordinary method of a typed module. The
 * tables of a Lua library have their own way to read a member, and toString in
 * that instruction gives the text of any value. */
static int plain_method(Function *f, Node *call, Chain *chain) {
  if (frontend_javascript(f->module) || f->lua_library || call->a->kind != N_GET ||
      call->a->c || private_lookup(call->a) || !strcmp(call->a->text, "toString") ||
      (chain && (call->flags & F_OPTIONAL))) {
    return 0;
  }
  for (Node *a = call->items; a; a = a->next) {
    if ((a->flags & F_SPREAD) || !(fixed_methods(f->module) || keeps_methods(a))) {
      return 0;
    }
  }
  return 1;
}

/* The kind that the function keeps for its parameter P of TYPE, or TYPE_UNKNOWN when it
   takes any value. */
static int parameter_kind(const SourceModule *m, const Node *p, Type *type,
                          int receiver) {
  int kind = frontend_javascript(m) || receiver || (p->flags & (F_OPTIONAL | F_REST))
                 ? TYPE_UNKNOWN
             : type->numeric_view ? ZX_OBJECT
                                  : signature_kind(type);
  /* Java accepts null for every parameter that is not a primitive. */
  int nullable = m->language && m->language->nonnull_primitives && kind != ZX_NUMBER &&
                 kind != ZX_BOOLEAN;
  /* ZX_VOID denotes the absence of a result. An undefined argument
   * still occupies a parameter slot and is carried as a dynamic value. */
  return kind == ZX_VOID || nullable ? TYPE_UNKNOWN : kind;
}

/* The function that CALL always reaches: a static method or a constructor of a class of
   a module, in a language whose programs can replace neither. */
static Node *fixed_function(Function *f, Node *call, const SourceModule **module) {
  Node *target = call->a;
  Node *name =
      target->kind == N_GET && !(call->flags & F_CONSTRUCT) ? target->a : target;
  Symbol *owner = name->kind == N_NAME ? frontend_resolve(name->symbol) : NULL;
  if (!owner || !owner->module || owner->written || !fixed_methods(f->module) ||
      !fixed_methods(owner->module) || !owner->declaration ||
      owner->declaration->kind != N_BIND ||
      ((call->flags | target->flags) & F_OPTIONAL)) {
    return NULL;
  }
  Node *function = owner->declaration->b;
  if (!function || function->kind != N_FUNCTION || !(function->flags & F_CLASS)) {
    return NULL;
  }
  if (name != target) {
    Symbol *member = name->type ? name->type->properties : NULL;
    while (member && strcmp(member->name, target->text)) {
      member = member->next;
    }
    function = member && member->declaration ? member->declaration->a : NULL;
  }
  *module = owner->module;
  return function && function->kind == N_FUNCTION && function->scope &&
                 function->source == owner->declaration->source &&
                 !(function->flags & (F_ASYNC | F_GENERATOR))
             ? function
             : NULL;
}

/* Calls the function that CALL always reaches by its number and puts its value in
   RESULT. Returns 0 if there is none or if the arguments do not fit. */
static int fixed_call(Function *f, Node *call, uint32_t *result) {
  const SourceModule *module;
  Node *function = fixed_function(f, call, &module);
  if (!function) {
    return 0;
  }
  Type *type = frontend_infer(f->frontend, function->scope, function);
  size_t given = 0;
  for (Node *a = call->items; a; a = a->next, given++) {
    if (a->flags & F_SPREAD) {
      return 0;
    }
  }
  if (type->rest || type->takes_arguments || given != type->arity) {
    return 0;
  }
  Function *caller = f;
  while (caller && caller->function != function) {
    caller = caller->parent;
  }
  if (!caller && !function->direct_ready) {
    function->target.function_index = reserve_function(f->frontend);
    function->direct_ready = DIRECT_RESERVED;
  }
  Words args = {0};
  push(&args, caller ? caller->index : function->target.function_index);
  Node *p = function->items;
  if (type->receiver) {
    push(&args, expression(f, call->a->a));
    p = p->next;
  }
  size_t i = 0;
  for (Node *a = call->items; a; a = a->next, p = p->next, i++) {
    uint32_t value = expression(f, a);
    int kind = parameter_kind(module, p, type->parameters[i], 0);
    push(&args, kind == ZX_NUMBER    ? TEMP(f, TYPED_UNBOX, ZX01_F64, value)
                : kind == ZX_BOOLEAN ? TEMP(f, TYPED_UNBOX, ZX01_BOOL, value)
                                     : value);
  }
  *result = temporary(f, ZX_OP_DIRECT, args.data, args.count);
  free(args.data);
  return 1;
}

/* A method that is declared to give a number or a boolean gives one. Overloads can
   differ, so all of them must say the same. */
static uint32_t declared_result(Function *f, Node *call, uint32_t value) {
  Type *method = frontend_infer(f->frontend, call->scope, call->a);
  int kind = method && method->result ? signature_kind(method->result) : TYPE_UNKNOWN;
  for (Type *other = kind == TYPE_UNKNOWN ? NULL : method->next; other;
       other = other->next) {
    if (!other->result || signature_kind(other->result) != kind) {
      return value;
    }
  }
  return kind == ZX_NUMBER    ? TEMP(f, TYPED_UNBOX, ZX01_F64, value)
         : kind == ZX_BOOLEAN ? TEMP(f, TYPED_UNBOX, ZX01_BOOL, value)
                              : value;
}

static uint32_t call_member(Function *f, Node *call, uint32_t receiver, Chain *chain) {
  if (plain_method(f, call, chain)) {
    note_member(f, call->a);
    note_prototype_read(f, call->a);
    Words args = {0};
    push(&args, receiver);
    push(&args, frontend_name(f->frontend, call->a->text));
    for (Node *a = call->items; a; a = a->next) {
      push(&args, expression(f, a));
    }
    uint32_t result = temporary(f, ZX_OP_METHOD, args.data, args.count);
    free(args.data);
    return fixed_methods(f->module) ? declared_result(f, call, result) : result;
  }
  uint32_t target = member_read(f, call->a, receiver);
  if (chain && (call->flags & F_OPTIONAL)) {
    chain_guard(f, target, chain);
  }
  Node list = {.kind = N_ARRAY,
               .items = call->items,
               .source = call->source,
               .start = call->start,
               .scope = call->scope};
  uint32_t values = expression(f, &list);
  uint32_t apply = TEMP(f, BUILTIN, ZX_BUILTIN_CALL_THIS);
  return TEMP(f, CALL, apply, target, receiver, values);
}

static uint32_t chain_call(Function *, Node *, Chain *);

/* One argument of a console line as Node writes it: -0 keeps its sign and a
 * big integer its n. */
static uint32_t console_text(Function *f, Node *item) {
  uint32_t value = expression(f, item);
  if (known_bigint(f->module, item)) {
    uint32_t text = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_STRING), value);
    return TEMP(f, ARITH, 0, text, string(f, "n"));
  }
  unsigned kinds = expression_kinds(f->module, item);
  if (kinds == K_STRING) {
    return value;
  }
  uint32_t out = f->registers++;
  EMIT(f, MOVE, out, TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_STRING), value));
  if (kinds & K_NUMBER) {
    uint32_t zero = TEMP(f, ARITH, binary_id("==="), value, number(f, 0));
    uint32_t skip = EMIT(f, BRANCH, zero, 0);
    uint32_t inverse = TEMP(f, ARITH, binary_id("/"), number(f, 1), value);
    uint32_t negative = TEMP(f, ARITH, binary_id("<"), inverse, number(f, 0));
    uint32_t positive = EMIT(f, BRANCH, negative, 0);
    EMIT(f, MOVE, out, string(f, "-0"));
    output(f)->code[skip].args[1] = output(f)->code[positive].args[1] =
        output(f)->length;
  }
  return out;
}

/* Whether a console call can format %j: when more arguments follow a first
 * argument that may be text other than a literal without %j. */
static void console_json(Node *n, SourceModule *m, int *json) {
  if (frontend_console_call(n) && n->items && n->items->next &&
      (expression_kinds(m, n->items) & K_STRING)) {
    Node *format = frontend_reference(n->items);
    *json |= format->kind != N_STRING || strstr(format->text, "%j") != NULL;
  }
  for (Node *child = n->a; child && !*json;
       child = n->kind == N_JSX ? child->next : NULL) {
    console_json(child, m, json);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3 && !*json; i++) {
    if (rest[i]) {
      console_json(rest[i], m, json);
    }
  }
  for (Node *item = n->items; item && !*json; item = item->next) {
    console_json(item, m, json);
  }
}

int frontend_console_json(SourceModule *m) {
  int json = 0;
  console_json(m->tree, m, &json);
  return json;
}

/* console.log, info or debug whose arguments print by themselves: one line of
 * them separated by spaces. The result is undefined. */
static uint32_t console_line(Function *f, Node *call) {
  /* The order that print has in the other languages, for the same bytes. */
  uint32_t print = TEMP(f, BUILTIN, ZX_BUILTIN_PRINT), line = 0;
  for (Node *item = call->items; item; item = item->next) {
    uint32_t text = console_text(f, item);
    line = item == call->items
               ? text
               : TEMP(f, ARITH, 0, TEMP(f, ARITH, 0, line, string(f, " ")), text);
  }
  TEMP(f, CALL, print, call->items ? line : string(f, ""));
  return undefined(f);
}

/* The function id a call can target directly: a plain identifier reading a
   capture-free function declaration that no write in the module tree can
   rebind, in this module, outside an optional chain. Zero when none. */
static uint32_t direct_callee(Function *f, Symbol *resolved, int method, int spreads,
                              int optional) {
  if (method || spreads || optional || !resolved || resolved->written) {
    return 0;
  }
  if (resolved->module && resolved->module != f->module) {
    return 0;
  }
  return resolved->declaration && resolved->declaration->direct_ready
             ? resolved->declaration->target.function_index
             : 0;
}

/* The linked graph accepts a direct call only when every declared parameter's
   argument carries a provable value type and the operand count matches the
   signature exactly. A typed unbox proves numbers and booleans, and stops
   cleanly when a caller violates the declared contract. Other declared kinds
   have no proving operation, so such sites stay dynamic calls. */
static int direct_arguments(Function *f, Type *fn, Words *args, uint32_t direct) {
  if (!direct || fn->rest || fn->takes_arguments || args->count - 1 != fn->arity) {
    return 0;
  }
  /* Every parameter needs a proving operation before any argument is
     wrapped; a callee whose signature types a parameter as anything other
     than number or boolean takes no matching typed signature and the call
     stays dynamic (boxed arguments). */
  for (size_t k = 0; k < fn->arity; k++) {
    Type *parameter = fn->parameters[k];
    if (parameter->optional) {
      continue;
    }
    int kind = signature_kind(parameter);
    if (kind != ZX_NUMBER && kind != ZX_BOOLEAN) {
      return 0;
    }
  }
  for (size_t k = 0; k < fn->arity; k++) {
    Type *parameter = fn->parameters[k];
    if (parameter->optional) {
      continue;
    }
    int kind = signature_kind(parameter);
    if (kind == ZX_NUMBER) {
      args->data[k + 1] = TEMP(f, TYPED_UNBOX, ZX01_F64, args->data[k + 1]);
    } else {
      args->data[k + 1] = TEMP(f, TYPED_UNBOX, ZX01_BOOL, args->data[k + 1]);
    }
  }
  return 1;
}

static uint32_t chain_expr(Function *f, Node *n, Chain *chain) {
  if (n->kind == N_NON_NULL || n->kind == N_CAST) {
    /* The value inside can be a plain name, which is no link of the chain. */
    return chain_member(n->a) ? chain_expr(f, n->a, chain) : expression(f, n->a);
  }
  if (n->kind == N_CALL && !(n->flags & F_PRIVATE_RECEIVER)) {
    return chain_call(f, n, chain);
  }
  /* Preserve intrinsic and namespace lookup on the ordinary prefix. Only
   * optional links need to share the chain's exit jumps. */
  Node *receiver = chain_base(n);
  uint32_t base = chain_optional(receiver) ? chain_expr(f, receiver, chain)
                                           : expression(f, receiver);
  if (n->flags & F_OPTIONAL) {
    chain_guard(f, base, chain);
  }
  if (n->kind == N_CALL) {
    return TEMP(f, CALL, expression(f, n->a), base);
  }
  if (n == chain->deletion) {
    if (n->c) {
      expression(f, n->b);
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
      EMIT(f, THROW, TEMP(f, CALL, error, string(f, "Cannot delete super property")));
      return undefined(f);
    }
    uint32_t key = n->kind == N_GET ? string(f, n->text) : expression(f, n->b);
    /* Box primitives for property deletion. Object(null) and Object(undefined)
     * allocate a fresh object, so keep those invalid bases for the TypeError. */
    uint32_t present = TEMP(f, UNARY, 0, is_nothing(f, base));
    uint32_t skip = EMIT(f, BRANCH, present, 0);
    uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
    EMIT(f, MOVE, base, TEMP(f, CALL, box, base));
    output(f)->code[skip].args[1] = output(f)->length;
    if (function_mode(f) == F_DYNAMIC_FUNCTION) { /* Sloppy code gets false. */
      uint32_t there = EMIT(f, BRANCH, is_nothing(f, base), 0);
      TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_DELETE), base, key);
      output(f)->code[there].args[1] = output(f)->length;
      uint32_t remove = TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_DELETE);
      uint32_t removed = TEMP(f, CALL, remove, base, member_key(f, n, key));
      return TEMP(f, UNARY, 0, TEMP(f, UNARY, 0, removed));
    }
    return TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_DELETE), base, key);
  }
  if (n->kind == N_GET) {
    double constant;
    if (!(n->flags & F_OPTIONAL) && frontend_math_constant(n, &constant)) {
      return number(f, constant);
    }
  }
  return member_read(f, n, base);
}

/* Numbers, strings and arrays call their built-in methods by name. A method
 * that an interface declares on an array type is a property of the value. */
static int builtin_method(Function *f, Node *call) {
  /* Named built-in calls look up the method on the receiver itself. Keep
   * the separate lookup base for super and private calls, even in defaults. */
  if (call->a->c || private_lookup(call->a)) {
    return 0;
  }
  Type *receiver = frontend_infer(f->frontend, call->scope, call->a->a);
  int kind = frontend_kind(receiver);
  return (kind == ZX_NUMBER || kind == ZX_STRING || kind == ZX_ARRAY) &&
         !frontend_declared_method(f->frontend, call->scope, receiver, call->a->text);
}

/* A function that one of the ECMAScript C modules exports. */
static uint32_t library_export(Function *f, SourceModule *library, const char *name) {
  Symbol *symbol = library ? frontend_find(library->scope, name, 0) : NULL;
  if (!symbol) {
    source_error(&f->module->source, 0, "no linked ECMAScript adapter has '%s'", name);
  }
  return TEMP(f, GLOBAL_GET, library->index, symbol->slot);
}

/* A symbol that the language gives by a name. */
static uint32_t well_known(Function *f, const char *name) {
  return TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_WELL_KNOWN_SYMBOL), string(f, name));
}

/* Lets LIBRARY add what it has. It gets the engine's functions itself. */
static uint32_t install_library(Function *f, SourceModule *library, const char *name) {
  return TEMP(f, CALL, library_export(f, library, name));
}

/* A page, a worker and a native command each own one host scope. Native
 * commands expose it through the timer host without installing a DOM. */
static uint32_t host_scope(Function *f) {
  uint32_t host = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_DOCUMENT));
  return TEMP(f, GET, host, string(f, "defaultView"));
}

/* A member of the window. Timers and the clock belong to every runner's timer
 * host; anything else needs the HTML document. */
static uint32_t window_member(Function *f, const char *name, int timer) {
  if (timer || !strcmp(name, "globalThis")) {
    return TEMP(f, GET, host_scope(f), string(f, name));
  }
  uint32_t document =
      TEMP(f, NATIVE, frontend_string(f->frontend, "html.document", 13));
  uint32_t window = TEMP(f, GET, TEMP(f, CALL, document), string(f, "defaultView"));
  return TEMP(f, GET, window, string(f, name));
}

/* An export of the module that gives awaitables ECMAScript's promise behavior. */
static uint32_t promise_export(Function *f, const char *name) {
  return library_export(f, f->module->javascript_promise, name);
}

/* Keeps a range of the module's start code when FUNCTION is live. */
static void demand_range(Function *f, SourceMethodRange range, uint32_t function) {
  SourceInitializer *span = source_alloc(&f->frontend->arena, sizeof *span);
  *span = (SourceInitializer){
      .function = f->frontend->runtime->program.modules[f->module->index].init,
      .first = range.first,
      .end = range.end,
      .slot = UINT32_MAX,
      .demanded_function = function,
      .next = f->module->initializers};
  f->module->initializers = span;
}

#include "pure.h"

/* Lets the linker leave out the start code from FIRST on, which only sets the variable
 * SYMBOL of this module, when nothing reads that variable. */
static void unread_range(Function *f, Symbol *symbol, uint32_t first) {
  uint32_t init = f->frontend->runtime->program.modules[f->module->index].init;
  if (!symbol || symbol->module != f->module || f->index != init ||
      first == output(f)->length) {
    return;
  }
  demand_range(f, (SourceMethodRange){.first = first, .end = output(f)->length},
               UINT32_MAX);
  f->module->initializers->slot = symbol->slot;
}

static SourceMethodRange *method_ranges(Function *f) {
  if (!f->module->method_ranges) {
    f->module->method_ranges = source_alloc(
        &f->frontend->arena, SOURCE_METHOD_COUNT * sizeof *f->module->method_ranges);
  }
  return f->module->method_ranges;
}

/* A range of start code for each method that takes patterns, from the library that
 * has the RegExp class. */
static void install_pattern_methods(Function *f, SourceModule *library) {
  SourceMethodRange *ranges = method_ranges(f);
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    const SourceMethod *method = &source_methods[i];
    if (!source_pattern_method(method)) {
      continue;
    }
    ranges[i].first = output(f)->length;
    TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_METHOD_DEFINE), number(f, method->core),
         string(f, method->name), number(f, method->length),
         library_export(f, library, method->export));
    ranges[i].end = output(f)->length;
    demand_range(f, ranges[i], UINT32_MAX);
  }
}

/* A range of start code for each method whose operands may need conversion. The
 * linker drops those that no call in live code asks for. */
static void install_methods(Function *f, int kind, SourceModule *library) {
  SourceMethodRange *ranges = method_ranges(f);
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    const SourceMethod *method = &source_methods[i];
    if (!method->export || (int)(method->core / SOURCE_METHOD_KIND) != kind ||
        source_pattern_method(method)) {
      continue;
    }
    ranges[i].first = output(f)->length;
    TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_METHOD_DEFINE), number(f, method->core),
         string(f, method->name), number(f, method->length),
         library_export(f, library, method->export));
    ranges[i].end = output(f)->length;
    demand_range(f, ranges[i], UINT32_MAX);
  }
}

/* Whether a method of that name can have a receiver of the KIND. An object can
 * wrap a plain value, but its own methods of these common names do not. */
static int may_be_kind(Type *type, int kind, const char *method) {
  int value = type ? frontend_kind(type) : TYPE_ANY;
  if (type && type->numeric_view) {
    return kind == SOURCE_VIEW_METHOD && !zx_buffer_or_data_view(type->numeric_view);
  }
  if (kind == SOURCE_ARRAY_METHOD || kind == SOURCE_VIEW_METHOD) {
    return value != ZX_OBJECT && value != ZX_STRING && value != ZX_NUMBER &&
           value != ZX_BOOLEAN && value != ZX_FUNCTION &&
           (value != ZX_ARRAY || kind == SOURCE_ARRAY_METHOD);
  }
  if (value == ZX_OBJECT) {
    return kind == SOURCE_TEXT_METHOD ? type->name && !strcmp(type->name, "String")
                                      : *method && strcmp(method, "toString");
  }
  return value == (kind == SOURCE_TEXT_METHOD ? ZX_STRING : ZX_NUMBER) ||
         (value != ZX_STRING && value != ZX_NUMBER && value != ZX_BOOLEAN &&
          value != ZX_ARRAY && value != ZX_FUNCTION);
}

/* Keeps the conversion function of the KIND's method NAME, or of every one. */
static void demand_methods(Function *f, int kind, const char *name) {
  if (kind == SOURCE_VIEW_METHOD) {
    /* Any module of the program can hold the library. The linker finds it. */
    for (uint32_t i = 0; f->frontend->names_views && i < SOURCE_METHOD_COUNT; i++) {
      if (source_methods[i].core / SOURCE_METHOD_KIND == SOURCE_VIEW_METHOD &&
          source_methods[i].export &&
          (!name || !strcmp(source_methods[i].name, name))) {
        SourceViewDemand *demand = source_alloc(&f->frontend->arena, sizeof *demand);
        *demand = (SourceViewDemand){f->index, i, f->frontend->view_demands};
        f->frontend->view_demands = demand;
      }
    }
    return;
  }
  SourceMethodRange *ranges = f->module->method_ranges;
  if (!ranges) {
    return;
  }
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    if (ranges[i].end && (int)(source_methods[i].core / SOURCE_METHOD_KIND) == kind &&
        (!name || !strcmp(source_methods[i].name, name))) {
      demand_range(f, ranges[i], f->index);
    }
  }
}

static int regexp_type(Type *type) {
  return type && type->kind == ZX_OBJECT && type->name && !strcmp(type->name, "RegExp");
}

/* A method that makes a RegExp from its operand unless that already is one. */
static void note_pattern(Function *f, const char *name, Node *operand) {
  if (f->module->javascript_regexp && language_reflects_patterns(f->module) &&
      (!name || !strcmp(name, "match") || !strcmp(name, "matchAll") ||
       !strcmp(name, "search")) &&
      !(operand && regexp_type(frontend_infer(f->frontend, operand->scope, operand)))) {
    f->frontend->regexp_parts |= REGEXP_OBJECTS | REGEXP_TRANSLATOR;
  }
}

static int plain_type(Type *type) {
  int kind = type ? frontend_kind(type) : TYPE_ANY;
  return kind == ZX_STRING || kind == ZX_NUMBER || kind == ZX_BOOLEAN ||
         kind == ZX_VOID || kind == ZX_NULL;
}

/* Whether the engine's operation takes the types of these operands as they are. */
static int plain_operands(Function *f, const char *operands, Node *items) {
  Node *operand = items;
  for (const char *takes = operands; *takes; takes += *takes != '*') {
    if (!operand) {
      return *takes != 't' && *takes != 'p' && *takes != '-';
    }
    if (*takes == '+') {
      return 1;
    }
    if (operand->flags & F_SPREAD) {
      return 0;
    }
    if (*takes == 'a') {
      operand = operand->next;
      continue;
    }
    Type *type = frontend_infer(f->frontend, operand->scope, operand);
    int kind = type ? frontend_kind(type) : TYPE_ANY;
    int absent = kind == ZX_VOID && (*takes == 'n' || *takes == 'o');
    int plain = *takes == 'n'   ? kind == ZX_NUMBER
                : *takes == 'l' ? kind == ZX_ARRAY
                : *takes == '*' ? plain_type(type)
                                : (kind == ZX_STRING && *takes != '-') ||
                                      (kind == ZX_FUNCTION && *takes == 'f');
    if (!absent && !plain) {
      return 0;
    }
    operand = operand->next;
  }
  return 1;
}

static const char *member_name(const Node *member) {
  return member->kind == N_GET                                    ? member->text
         : member->kind == N_INDEX && member->b->kind == N_STRING ? member->b->text
                                                                  : NULL;
}

/* The kind of plain value whose prototype N is, or -1. */
static int prototype_kind(Node *n) {
  if (n->kind == N_GET && frontend_builtin(n) == ZX_BUILTIN_PROTOTYPE) {
    for (int kind = 0; kind < SOURCE_METHOD_KINDS; kind++) {
      if (!strcmp(n->a->text, source_method_owners[kind])) {
        return kind;
      }
    }
    for (int kind = ZX_TA_I8; kind < ZX_TA_COUNT; kind++) {
      if (!zx_buffer_or_data_view(kind) && !strcmp(n->a->text, zx_view_names[kind])) {
        return SOURCE_VIEW_METHOD;
      }
    }
  }
  return -1;
}

/* Notes a method call. The engine's core takes plain operands; only others need a
 * function of the source language. */
static void note_method(Function *f, Node *call) {
  const char *name = call->a ? member_name(call->a) : NULL;
  if ((!f->module->method_ranges && !f->frontend->names_views) || !name) {
    return;
  }
  Type *receiver = NULL;
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    const SourceMethod *method = &source_methods[i];
    int kind = (int)(method->core / SOURCE_METHOD_KIND);
    if (!method->export || strcmp(method->name, name)) {
      continue;
    }
    if (!receiver) {
      receiver = frontend_infer(f->frontend, call->a->a->scope, call->a->a);
    }
    if (prototype_kind(call->a->a) == kind ||
        (may_be_kind(receiver, kind, name) &&
         !plain_operands(f, method->operands, call->items))) {
      demand_methods(f, kind, name);
      note_pattern(f, name, call->items);
    }
  }
}

/* Notes a member read that gives a plain value's method, which any receiver can
 * then use, or that can give one under a computed name. */
static void note_member(Function *f, Node *member) {
  const char *name = member_name(member);
  int prototype = name ? prototype_kind(member->a) : -1;
  if (prototype >= 0) {
    demand_methods(f, prototype, name);
    if (prototype == SOURCE_TEXT_METHOD) {
      /* A generic string method can escape onto an unrelated object. The
       * eventual call need not mention either String or its prototype. */
      if (strcmp(name, "toString") && strcmp(name, "valueOf")) {
        demand_prototype(f, PROTOTYPE_OBJECT);
      }
      note_pattern(f, name, NULL);
    }
    return;
  }
  if (name) {
    int linked = f->module->method_ranges || f->frontend->names_views;
    for (size_t i = 0; linked && i < SOURCE_METHOD_COUNT; i++) {
      if (source_methods[i].export && !strcmp(source_methods[i].name, name)) {
        Type *owner = frontend_infer(f->frontend, member->a->scope, member->a);
        int kind = owner ? frontend_kind(owner) : TYPE_ANY;
        if (may_be_kind(owner, SOURCE_VIEW_METHOD, name)) {
          demand_methods(f, SOURCE_VIEW_METHOD, name);
        } else if (kind == ZX_STRING || kind == ZX_NUMBER || kind == ZX_ARRAY) {
          demand_methods(f,
                         kind == ZX_STRING   ? SOURCE_TEXT_METHOD
                         : kind == ZX_NUMBER ? SOURCE_NUMBER_METHOD
                                             : SOURCE_ARRAY_METHOD,
                         name);
          note_pattern(f, name, NULL);
        }
        return;
      }
    }
    return;
  }
  Type *key = frontend_infer(f->frontend, member->b->scope, member->b);
  Type *owner = frontend_infer(f->frontend, member->a->scope, member->a);
  if (key && (key->kind == TYPE_SYMBOL || frontend_kind(key) == ZX_NUMBER)) {
    return;
  }
  if (language_reflects_patterns(f->module) &&
      (frontend_kind(owner) >= TYPE_ANY || regexp_type(owner))) {
    f->frontend->regexp_parts |= REGEXP_ALL & ~REGEXP_OBJECTS;
  }
  for (int kind = 0; kind < SOURCE_METHOD_KINDS; kind++) {
    if (may_be_kind(owner, kind, "")) {
      /* A view's methods come with the names of the array's. */
      f->frontend->dynamic_methods |=
          1u << kind | (kind == SOURCE_VIEW_METHOD ? 1u << SOURCE_ARRAY_METHOD : 0);
    }
  }
}

static void demand_prototype(Function *f, int which) {
  if (which >= PROTOTYPE_COUNT || !(f->module->prototypes >> which & 1)) {
    return;
  }
  frontend_ask_prototype(f->frontend, f->index, which);
  SourceMethodRange *ranges = f->module->prototype_ranges;
  if (ranges && ranges[which].end > ranges[which].first) {
    demand_range(f, ranges[which], f->index);
  }
}

static int named_object(Type *type, const char *name) {
  return type && type->kind == ZX_OBJECT && type->name && !strcmp(type->name, name);
}

/* Whether a value of TYPE may be a function, or a Boolean, Symbol or BigInt
 * value or wrapper. An unknown type may be either. */
static int may_be_function(Type *type) {
  int kind = frontend_kind(type);
  return kind == ZX_FUNCTION || kind >= TYPE_ANY;
}

static int may_be_wrapped(Type *type) {
  int kind = frontend_kind(type);
  return kind == ZX_BOOLEAN || kind >= TYPE_ANY || named_object(type, "Boolean") ||
         named_object(type, "Symbol") || named_object(type, "BigInt");
}

/* A language whose primitive values are never objects has only the big integers of its
 * own helper text, which carry their type. */
static int primitive_methods(Function *f, Type *type) {
  return f->module->language && f->module->language->nonnull_primitives
             ? type && type->kind == TYPE_BIGINT
             : may_be_wrapped(type);
}

static int may_be_object(Type *type) {
  int kind = frontend_kind(type);
  return kind == ZX_OBJECT || kind >= TYPE_ANY;
}

/* An array converts its items with join. */
static int may_hold_object(Type *type) {
  int kind = frontend_kind(type);
  return kind >= TYPE_ANY ||
         (kind == ZX_ARRAY && (!type->element || may_be_object(type->element) ||
                               frontend_kind(type->element) == ZX_ARRAY));
}

static int converts_values(const Function *f) {
  return ecmascript_operators(f->module) &&
         !(f->module->language && f->module->language->plain_operands);
}

/* An operand that ToPrimitive may convert with its methods. */
static void note_conversion(Function *f, Node *operand) {
  if (operand) {
    Type *type = frontend_infer(f->frontend, operand->scope, operand);
    if (regexp_type(type) || frontend_kind(type) >= TYPE_ANY || may_hold_object(type)) {
      f->frontend->regexp_parts |= REGEXP_TEXT;
    }
  }
  if (!f->module->prototypes || !operand) {
    return;
  }
  /* A number, text, boolean or nothing converts without these methods. The
   * operand kinds follow the values of untyped code through its calls. */
  if (ecmascript_operators(f->module) &&
      !(expression_kinds(f->module, operand) & K_OTHER)) {
    return;
  }
  Type *type = frontend_infer(f->frontend, operand->scope, operand);
  if (may_be_object(type) || frontend_kind(type) == ZX_ARRAY) {
    demand_prototype(f, PROTOTYPE_OBJECT);
  }
  if (may_be_function(type)) {
    if (converts_values(f)) {
      /* The conversion can be the only reference to Function.prototype. */
      frontend_ask_prototype(f->frontend, f->index, PROTOTYPE_FUNCTION);
    } else {
      demand_prototype(f, PROTOTYPE_FUNCTION);
    }
  }
  /* A Boolean, Symbol or BigInt wrapper converts with the wrapper methods,
   * but the code that makes one keeps them: see note_wrapper. */
}

static int one_of(const char *name, const char *const *names) {
  for (; *names; names++) {
    if (!strcmp(name, *names)) {
      return 1;
    }
  }
  return 0;
}

/* A member NAME of RECEIVER, or a computed one when NAME is NULL, that may be
 * a method of one of the three prototypes. */
static int may_be_wrapper_kind(Function *, Node *);

/* An array whose elements the operand kinds prove to be no objects. */
static int primitive_elements(Function *f, Node *receiver) {
  unsigned elements;
  return ecmascript_operators(f->module) &&
         array_elements(f->module, receiver, &elements) && !(elements & K_OTHER);
}

static void note_prototype_member(Function *f, Node *receiver, const char *name) {
  if (!f->module->prototypes || !receiver) {
    return;
  }
  Type *type = frontend_infer(f->frontend, receiver->scope, receiver);
  int kind = frontend_kind(type);
  if (!name) {
    demand_prototype(f, PROTOTYPE_OBJECT);
    if (may_be_function(type)) {
      demand_prototype(f, PROTOTYPE_FUNCTION);
    }
    if (primitive_methods(f, type) && language_reflects_prototypes(f->module)) {
      demand_prototype(f, PROTOTYPE_WRAPPER);
    }
    return;
  }
  static const char *const own[] = {"hasOwnProperty", "isPrototypeOf",
                                    "propertyIsEnumerable", NULL};
  static const char *const reads[] = {"join",     "concat",         "sort",
                                      "toString", "toLocaleString", NULL};
  int object =
      one_of(name, own) ||
      (!strcmp(name, "toLocaleString") && kind != ZX_NUMBER && kind != ZX_ARRAY) ||
      (!strcmp(name, "toString") && may_be_object(type)) ||
      (!strcmp(name, "valueOf") && kind != ZX_NUMBER && kind != ZX_STRING &&
       kind != ZX_BOOLEAN) ||
      (one_of(name, reads) && may_hold_object(type) &&
       !primitive_elements(f, receiver));
  if (object) {
    demand_prototype(f, PROTOTYPE_OBJECT);
  }
  if ((!strcmp(name, "call") || !strcmp(name, "apply") || !strcmp(name, "bind") ||
       !strcmp(name, "toString")) &&
      may_be_function(type)) {
    demand_prototype(f, PROTOTYPE_FUNCTION);
  }
  if ((!strcmp(name, "toString") || !strcmp(name, "valueOf") ||
       !strcmp(name, "description")) &&
      primitive_methods(f, type) && may_be_wrapper_kind(f, receiver)) {
    demand_prototype(f, PROTOTYPE_WRAPPER);
  }
}

static int converting_operator(const char *op) {
  static const char *const operators[] = {
      "+",  "-",   "*",  "/",  "%",  "**",  "<",   ">",    "<=", ">=", "==",
      "!=", "&",   "|",  "^",  "<<", ">>",  ">>>", "+=",   "-=", "*=", "/=",
      "%=", "**=", "&=", "|=", "^=", "<<=", ">>=", ">>>=", NULL};
  return one_of(op, operators);
}

/* A member read: a literal name, or a computed key that is no number or
 * symbol and converts with ToPropertyKey. */
static void note_prototype_read(Function *f, Node *member) {
  if (!f->module->prototypes) {
    return;
  }
  const char *name = member_name(member);
  if (!name && member->kind == N_INDEX) {
    Type *key = frontend_infer(f->frontend, member->b->scope, member->b);
    if (key && (key->kind == TYPE_SYMBOL || frontend_kind(key) == ZX_NUMBER)) {
      const char *symbol = member_name(member->b);
      if (symbol &&
          (!strcmp(symbol, "toPrimitive") || !strcmp(symbol, "toStringTag")) &&
          may_be_wrapper_kind(f, member->a)) {
        demand_prototype(f, PROTOTYPE_WRAPPER);
      }
      return;
    }
    note_conversion(f, member->b);
  }
  if (name || member->kind == N_INDEX) {
    note_prototype_member(f, member->a, name);
  }
}

/* A name the language or the host supplies, not the program. */
static int library_name(Node *n) {
  if (n->kind != N_NAME) {
    return 0;
  }
  Symbol *symbol = n->symbol ? frontend_resolve(n->symbol) : NULL;
  return frontend_builtin(n) >= 0 || (symbol && symbol->builtin != -1);
}

/* Whether a value can be a boolean, a symbol or a big integer, or a wrapper of
 * one, by the operand kinds that follow untyped code through its calls. */
static int may_be_wrapper_kind(Function *f, Node *n) {
  return !ecmascript_operators(f->module) ||
         (expression_kinds(f->module, n) & (K_BOOL | K_BIGINT | K_OTHER));
}

/* Code that may make a Boolean, Symbol or BigInt wrapper object keeps their
 * methods, because a wrapper converts with them wherever it goes: their
 * functions constructed, or Object called with such a value. A module where
 * one of these functions escapes as a value keeps them as start code. */
static void note_wrapper(Function *f, Node *call) {
  Node *callee = call->a;
  /* Object.assign makes a wrapper of a plain target, as Object does. */
  if (callee->kind == N_GET && !strcmp(callee->text, "assign") &&
      callee->a->kind == N_NAME && !strcmp(callee->a->text, "Object")) {
    callee = callee->a;
  }
  if (callee->kind != N_NAME || !library_name(callee)) {
    return;
  }
  const char *name = callee->text;
  Type *type = call->items && !strcmp(name, "Object")
                   ? frontend_infer(f->frontend, call->items->scope, call->items)
                   : NULL;
  int wraps = type &&
              (may_be_wrapped(type) || type->kind == TYPE_BIGINT ||
               type->kind == TYPE_SYMBOL || (call->items->flags & F_SPREAD)) &&
              ((call->items->flags & F_SPREAD) || may_be_wrapper_kind(f, call->items));
  if (wraps || ((call->flags & F_CONSTRUCT) &&
                (!strcmp(name, "Boolean") || !strcmp(name, "Symbol") ||
                 !strcmp(name, "BigInt")))) {
    demand_prototype(f, PROTOTYPE_WRAPPER);
  }
}

/* Whether ARGUMENT is the function that an array's method calls and never converts. */
static int only_called(Function *f, const Node *call, Node *argument) {
  static const char *const methods[] = {
      "every",         "filter",  "find",    "findIndex", "findLast",
      "findLastIndex", "flatMap", "forEach", "map",       "reduce",
      "reduceRight",   "some",    "sort",    "toSorted",  NULL};
  const Node *callee = call->a;
  return argument == call->items && callee->kind == N_GET &&
         one_of(callee->text, methods) &&
         frontend_kind(frontend_infer(f->frontend, callee->a->scope, callee->a)) ==
             ZX_ARRAY &&
         frontend_kind(frontend_infer(f->frontend, argument->scope, argument)) ==
             ZX_FUNCTION;
}

/* A method call, and the arguments that a builtin converts. */
static void note_prototype_call(Function *f, Node *call) {
  if (!f->module->prototypes || !call->a) {
    return;
  }
  note_wrapper(f, call);
  if (call->a->kind == N_GET || call->a->kind == N_INDEX) {
    note_prototype_read(f, call->a);
  }
  /* A call into the program's own code converts nothing by itself: its body
   * is noted where it converts. A builtin, a host class or a method of a
   * value the compiler cannot tell may convert any argument. */
  static const char *const plain[] = {"keys",
                                      "values",
                                      "entries",
                                      "assign",
                                      "freeze",
                                      "isFrozen",
                                      "seal",
                                      "isSealed",
                                      "create",
                                      "getPrototypeOf",
                                      "setPrototypeOf",
                                      "is",
                                      "preventExtensions",
                                      "isExtensible",
                                      "getOwnPropertyNames",
                                      "getOwnPropertySymbols",
                                      "isArray",
                                      "of",
                                      "from",
                                      NULL};
  static const char *const quiet[] = {"console", "JSON", "Promise", NULL};
  static const char *const hosts[] = {"RegExp",
                                      "Date",
                                      "URL",
                                      "URLSearchParams",
                                      "Headers",
                                      "FormData",
                                      "TextEncoder",
                                      "TextDecoder",
                                      "DataView",
                                      "ArrayBuffer",
                                      "Int8Array",
                                      "Uint8Array",
                                      "Uint8ClampedArray",
                                      "Int16Array",
                                      "Uint16Array",
                                      "Int32Array",
                                      "Uint32Array",
                                      "Float32Array",
                                      "Float64Array",
                                      "BigInt64Array",
                                      "BigUint64Array",
                                      "String",
                                      "Number",
                                      "Boolean",
                                      "Symbol",
                                      "BigInt",
                                      NULL};
  Node *callee = call->a;
  int converts = 0;
  if (callee->kind == N_NAME) {
    converts = library_name(callee);
  } else if (callee->kind == N_GET || callee->kind == N_INDEX) {
    Node *base = callee->a;
    if (library_name(base)) {
      converts = !one_of(base->text, quiet) &&
                 !(!strcmp(base->text, "Object") && callee->kind == N_GET &&
                   one_of(callee->text, plain)) &&
                 !(!strcmp(base->text, "Array") && callee->kind == N_GET &&
                   one_of(callee->text, plain));
    } else {
      Type *type = frontend_infer(f->frontend, base->scope, base);
      int kind = frontend_kind(type);
      /* A borrowed method converts its explicit receiver too. */
      const char *name = member_name(callee);
      int indirect =
          kind == ZX_FUNCTION && (!name || !strcmp(name, "call") ||
                                  !strcmp(name, "apply") || !strcmp(name, "bind"));
      converts = indirect || kind >= TYPE_ANY || kind == ZX_STRING ||
                 kind == ZX_NUMBER || kind == ZX_BOOLEAN || kind == ZX_ARRAY ||
                 (kind == ZX_OBJECT && type->name && one_of(type->name, hosts));
    }
  }
  if (converts) {
    for (Node *argument = call->items; argument; argument = argument->next) {
      if (!only_called(f, call, argument)) {
        note_conversion(f, argument);
      }
    }
  }
}

/* Reflection can reach every method, so a module that reflects keeps the part. A
 * library's image has no parents. Its start code asks for the kind instead, which tells
 * a program that takes in the image. */
static void ask_prototype(Function *f, int which, const char *name) {
  SourceModule *module = f->module;
  if (!(module->prototypes >> which & 1)) {
    return;
  }
  int escapes = (which == PROTOTYPE_WRAPPER && module->escapes_wrappers) ||
                (which == PROTOTYPE_SYMBOL && module->escapes_symbol) ||
                (which == PROTOTYPE_BIG && module->escapes_big);
  int always =
      escapes || (module->reflects_prototypes && language_reflects_prototypes(module));
  if (always) {
    frontend_ask_prototype(f->frontend, UINT32_MAX, which);
  }
  if (f->frontend->package_entry) {
    SourceMethodRange range = {.first = output(f)->length};
    TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE), string(f, name));
    range.end = output(f)->length;
    if (!always) {
      if (!module->prototype_ranges) {
        module->prototype_ranges = source_alloc(
            &f->frontend->arena, PROTOTYPE_COUNT * sizeof *module->prototype_ranges);
      }
      module->prototype_ranges[which] = range;
      demand_range(f, range, UINT32_MAX);
    }
  }
}

/* The function that fills tables by the language's rules. Without changes to a class,
 * only the code that can meet unusual pairs keeps it. */
static void install_table_fill(Function *f, SourceModule *library) {
  SourceMethodRange *range = source_alloc(&f->frontend->arena, sizeof *range);
  range->first = output(f)->length;
  uint32_t fill = install_library(f, library, "installTableFill");
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_METHOD_DEFINE),
       number(f, SOURCE_TABLE_FILL), string(f, ""), number(f, 0), fill);
  range->end = output(f)->length;
  if (!f->module->changes_tables) {
    demand_range(f, *range, UINT32_MAX);
    f->module->table_fill = range;
  }
}

/* Whether the entries of a new map may hold something else than arrays. */
static void note_table_source(Function *f, Node *n, int id) {
  if (f->module->table_fill && n->items &&
      (id == ZX_BUILTIN_MAP || id == ZX_BUILTIN_WEAK_MAP)) {
    Type *source = frontend_infer(f->frontend, n->scope, n->items);
    Type *item = source ? frontend_from_element(f->frontend, source) : NULL;
    if (!item || frontend_kind(item) != ZX_ARRAY) {
      demand_range(f, *f->module->table_fill, f->index);
    }
  }
}

/* Evaluating the expression always gives a primitive, whatever its operands
 * are. Declared types do not count: a cast can hide a promise. */
static int primitive_result(Node *n) {
  switch (n->kind) {
  case N_NUMBER:
  case N_STRING:
  case N_BOOL:
  case N_NULL:
  case N_UNDEFINED:
  case N_BIGINT:
  case N_POSTFIX:
    return 1;
  case N_UNARY: /* The parser's own operators start with a bracket. */
    return n->text[0] != '[';
  case N_CAST:
  case N_NON_NULL:
    return primitive_result(n->a);
  case N_BINARY:
    if (!strcmp(n->text, "&&") || !strcmp(n->text, "||") || !strcmp(n->text, "??")) {
      return primitive_result(n->a) && primitive_result(n->b);
    }
    if (!strcmp(n->text, ",") || !strcmp(n->text, "=")) {
      return primitive_result(n->b);
    }
    return strcmp(n->text, "&&=") && strcmp(n->text, "||=") &&
           strcmp(n->text, "?"
                           "?=");
  case N_CONDITIONAL:
    return primitive_result(n->b) && primitive_result(n->c);
  default:
    return 0;
  }
}

static int returns_primitives(Node *n) {
  if (!n || n->kind == N_FUNCTION) {
    return 1;
  }
  if (n->kind == N_RETURN && n->a && !primitive_result(n->a)) {
    return 0;
  }
  for (Node *item = n->items; item; item = item->next) {
    if (!returns_primitives(item)) {
      return 0;
    }
  }
  return returns_primitives(n->a) && returns_primitives(n->b) &&
         returns_primitives(n->c) && returns_primitives(n->d);
}

/* A call of an async function the source declares gives the engine's own
 * awaitable, which can be waited for as it is. */
static int async_call(Node *n) {
  if (n->kind != N_CALL || (n->flags & (F_CONSTRUCT | F_OPTIONAL)) ||
      n->a->kind != N_NAME) {
    return 0;
  }
  Symbol *symbol = frontend_resolve(n->a->symbol);
  Node *declaration = symbol && !symbol->written ? symbol->declaration : NULL;
  return declaration && declaration->kind == N_FUNCTION &&
         (declaration->flags & (F_ASYNC | F_GENERATOR)) == F_ASYNC;
}

/* Waits for VALUE; SOURCE is its expression when there is one. An object can
 * have a "then" of its own, which only ECMAScript's rules look for. Python's
 * rules decide what else can be waited for. */
static uint32_t await_value(Function *f, Node *source, uint32_t value) {
  if (f->module->await_library) {
    value =
        TEMP(f, CALL, library_export(f, f->module->await_library, "awaitable"), value);
  }
  if (f->module->javascript_promise &&
      !(source && (primitive_result(source) || async_call(source)))) {
    value = TEMP(f, CALL, promise_export(f, "adopt"), value);
  }
  return TEMP(f, AWAIT, value);
}

/* A call Math.name(...) as an operation on Numbers, or 0. All arguments are
 * evaluated before the first becomes a Number. */
static uint32_t math_operation(Function *f, Node *call) {
  int operation = f->frontend->changes_math || !ecmascript_operators(f->module)
                      ? 0
                      : frontend_math_operation(call);
  if (!operation) {
    return 0;
  }
  Words values = {0};
  for (Node *argument = call->items; argument; argument = argument->next) {
    note_conversion(f, argument);
    push(&values, expression(f, argument));
  }
  size_t i = 0;
  for (Node *argument = call->items; argument; argument = argument->next, i++) {
    OperandRule rule = argument_rule(f->module, argument);
    if (rule.rules) {
      values.data[i] = TEMP(f, UNARY, 2, values.data[i], rule_function(f, rule));
    } else if (values.count == 1) {
      values.data[i] = TEMP(f, UNARY, 2, values.data[i]);
    }
  }
  uint32_t result = values.data[0];
  if (operation < NUMERIC_BINARY) {
    result = TEMP(f, UNARY, (uint32_t)operation, result);
  }
  for (i = 1; i < values.count; i++) {
    result = TEMP(f, ARITH, (uint32_t)operation, result, values.data[i]);
  }
  free(values.data);
  return result;
}

/* A call of a number function of Java's frontend as an operation on Numbers, or 0. */
static uint32_t java_number(Function *f, Node *call) {
  static const struct {
    const char *name;
    uint32_t operation;
  } functions[] = {{"java_f32", NUMERIC_FLOAT},
                   {"java_i32", NUMERIC_INTEGER},
                   {"java_float_bits", NUMERIC_FLOAT_BITS},
                   {"java_bits_float", NUMERIC_BITS_FLOAT},
                   {"java_mul32", NUMERIC_PRODUCT}};

  Symbol *s = call->a->kind == N_NAME ? frontend_resolve(call->a->symbol) : NULL;
  if (!s || !s->module || !s->module->c99 || strncmp(s->name, "java_", 5)) {
    return 0;
  }
  const char *path = strstr(s->module->path, "/frontends/java/numeric.c");
  if (!path || strcmp(path, "/frontends/java/numeric.c")) {
    return 0;
  }
  uint32_t operation = 0, values[2], count = 0;
  for (size_t i = 0; i < sizeof functions / sizeof *functions; i++) {
    operation = strcmp(s->name, functions[i].name) ? operation : functions[i].operation;
  }
  for (Node *n = call->items; n; n = n->next, count++) {
    Type *type =
        (n->flags & F_SPREAD) ? NULL : frontend_infer(f->frontend, n->scope, n);
    if (!type || signature_kind(type) != ZX_NUMBER) {
      return 0;
    }
  }
  if (!operation || count != (operation == NUMERIC_PRODUCT ? 2 : 1)) {
    return 0;
  }
  count = 0;
  for (Node *n = call->items; n; n = n->next) {
    values[count++] = TEMP(f, TYPED_UNBOX, ZX01_F64, expression(f, n));
  }
  return count == 1 ? TEMP(f, UNARY, operation, values[0])
                    : TEMP(f, ARITH, operation, values[0], values[1]);
}

/* Math.name(x) and Reflect.name(x) call a small function of the ECMAScript
 * adapter. That function still honours a replaced method, and converts its
 * arguments as the method does. The method is read before the arguments, which
 * may replace it, and is passed first. Other argument counts, spreads and aliases
 * use the ordinary method. */
static uint32_t namespace_call(Function *f, Node *n) {
  static const struct {
    const char *space, *names;
    size_t arity;
  } calls[] = {{"Math", " random ", 0},
               {"Math",
                " abs acos acosh asin asinh atan atanh cbrt ceil clz32 cos cosh exp "
                "expm1 floor fround f16round log log10 log1p log2 round sign sin sinh "
                "sqrt tan tanh trunc ",
                1},
               {"Math", " atan2 hypot imul max min pow ", 2},
               {"Reflect", " get has ", 2},
               {"Reflect", " apply set ", 3}};

  Node *callee = n->a;
  if (callee->kind != N_GET || callee->a->kind != N_NAME ||
      ((n->flags | callee->flags) & F_OPTIONAL) || (n->flags & F_CONSTRUCT)) {
    return 0;
  }
  Symbol *space = frontend_resolve(callee->a->symbol);
  SourceModule *library = NULL;
  if (space && space->builtin == -2 && !strcmp(space->name, "Math")) {
    library = f->module->javascript_math;
  } else if (space && space->builtin == FRONTEND_WINDOW_MEMBER &&
             !strcmp(space->name, "Reflect")) {
    if (python_receiver_call(f->module, callee, n)) {
      /* Only the Python support code says this, with a list of arguments, and no
         program can replace the method: the engine's own call does it. */
      uint32_t call[4] = {TEMP(f, BUILTIN, ZX_BUILTIN_CALL_WITH_RECEIVER)};
      uint32_t used = 1;
      for (Node *a = n->items; a; a = a->next) {
        call[used++] = expression(f, a);
      }
      return temporary(f, ZX_OP_CALL, call, used);
    }
    library = f->module->javascript_reflect;
  }
  char word[32], name[40];
  if (!library ||
      snprintf(word, sizeof word, " %s ", callee->text) >= (int)sizeof word) {
    return 0;
  }
  size_t count = 0;
  for (Node *a = n->items; a; a = a->next) {
    if (a->flags & F_SPREAD) {
      return 0;
    }
    count++;
  }
  for (size_t i = 0; i < sizeof calls / sizeof *calls; i++) {
    if (calls[i].arity != count || strcmp(calls[i].space, space->name) ||
        !strstr(calls[i].names, word)) {
      continue;
    }
    snprintf(name, sizeof name, "direct_%s", callee->text);
    Symbol *function = frontend_find(library->scope, name, 0);
    if (!function) {
      source_error(n->source, n->start, "ECMAScript adapter has no '%s'", name);
    }
    Words args = {0};
    push(&args, TEMP(f, GLOBAL_GET, library->index, function->slot));
    uint32_t method = expression(f, callee);
    push(&args, method);
    for (Node *a = n->items; a; a = a->next) {
      uint32_t value = expression(f, a);
      push(&args, value);
    }
    uint32_t result = temporary(f, ZX_OP_CALL, args.data, args.count);
    free(args.data);
    return result;
  }
  return 0;
}

/* The receiver of a built-in method. A table declared as an array becomes one. */
static uint32_t method_owner(Function *f, Node *call, uint32_t value) {
  Type *type =
      f->lua_library ? frontend_infer(f->frontend, call->scope, call->a->a) : 0;
  return type && frontend_kind(type) == ZX_ARRAY ? list_value(f, value) : value;
}

static uint32_t chain_call(Function *f, Node *original, Chain *chain) {
  uint32_t computed = math_operation(f, original);
  if (computed) {
    return computed;
  }
  Node unwrapped = *original;
  unwrapped.a = frontend_reference(original->a);
  Node *n = &unwrapped;
  int id = frontend_builtin(n->a);
  if (id >= 0 && !chain_optional(n->a)) {
    /* A statically bound intrinsic is present. Remove this guard before
     * ordinary call lowering so it cannot re-enter the same chain. */
    Node call = *n;
    call.flags &= ~F_OPTIONAL;
    return expression(f, &call);
  }
  Node named = *n, exported;
  if (called_export(f, n, &exported)) {
    named.a = &exported;
    n = &named;
  }
  note_method(f, n);
  note_prototype_call(f, n);
  int method = n->a->kind == N_GET && builtin_method(f, n);
  int spreads = 0;
  for (Node *a = n->items; a; a = a->next) {
    if (a->flags & F_SPREAD) {
      spreads = 1;
    }
  }
  /* A plain identifier calling a capture-free function declaration that no
     write can rebind targets the emitted function directly: the runtime
     calls it by id, skipping the binding read and dynamic dispatch. */
  uint32_t direct = direct_callee(f, n->a->kind == N_NAME ? n->a->symbol : NULL, method,
                                  spreads, (n->flags & F_OPTIONAL) || chain != NULL);
  uint32_t receiver;
  if (n->a->kind == N_GET || n->a->kind == N_INDEX) {
    Node *base_node = n->a->a;
    receiver = chain_member(base_node) ? chain_expr(f, base_node, chain)
                                       : expression(f, base_node);
    if (n->a->flags & F_OPTIONAL) {
      chain_guard(f, receiver, chain);
    }
    if ((!method || (n->flags & F_OPTIONAL)) && needs_receiver(f, n)) {
      return call_member(f, n, receiver, chain);
    }
    if (method) {
      receiver = method_owner(f, n, receiver);
    }
    /* A typed callback can omit `this` and still be absent. Resolve it once,
     * before evaluating any arguments (including spreads), and guard the
     * function value independently of the optional receiver. */
    if (!method) {
      receiver = member_read(f, n->a, receiver);
      if (n->flags & F_OPTIONAL) {
        chain_guard(f, receiver, chain);
      }
    }
  } else {
    receiver = direct               ? direct
               : chain_member(n->a) ? chain_expr(f, n->a, chain)
                                    : expression(f, n->a);
    if (n->flags & F_OPTIONAL) {
      chain_guard(f, receiver, chain);
    }
  }
  if (spreads) {
    Words pairs = {0};
    for (Node *a = n->items; a; a = a->next) {
      if (a->flags & F_SPREAD) {
        push(&pairs, list_value(f, expression(f, a->a)));
        push(&pairs, TEMP(f, BOOLEAN, 1));
      } else {
        push(&pairs, expression(f, a));
        push(&pairs, TEMP(f, BOOLEAN, 0));
      }
    }
    uint32_t result;
    if (method) {
      Words all = {0};
      push(&all, receiver);
      push(&all, frontend_name(f->frontend, n->a->text));
      for (size_t i = 0; i < pairs.count; i++) {
        push(&all, pairs.data[i]);
      }
      result = temporary(f, ZX_OP_METHOD_SPREAD, all.data, all.count);
      free(all.data);
    } else {
      Words all = {0};
      push(&all, receiver);
      for (size_t i = 0; i < pairs.count; i++) {
        push(&all, pairs.data[i]);
      }
      result = temporary(f, ZX_OP_CALL_SPREAD, all.data, all.count);
      free(all.data);
    }
    free(pairs.data);
    return result;
  }
  Words args = {0};
  if (method) {
    push(&args, receiver);
    push(&args, frontend_name(f->frontend, n->a->text));
  } else {
    push(&args, receiver);
  }
  for (Node *a = n->items; a; a = a->next) {
    push(&args, expression(f, a));
  }
  if (!method && (n->a->kind == N_GET || n->a->kind == N_INDEX)) {
    Type *fn_type = frontend_infer(f->frontend, n->scope, n->a);
    size_t fixed =
        fn_type->takes_arguments ? 0 : fn_type->arity - (fn_type->rest ? 1 : 0);
    for (size_t i = args.count - 1; i < fixed; i++) {
      push(&args, undefined(f));
    }
  }
  uint32_t result = temporary(f,
                              direct   ? ZX_OP_DIRECT
                              : method ? ZX_OP_METHOD
                                       : ZX_OP_CALL,
                              args.data, args.count);
  free(args.data);
  return result;
}

typedef enum {
  BIND_LOCAL,
  BIND_CAPTURE,
  BIND_EXISTING,
  BIND_LEXICAL,
  BIND_ASSIGN
} BindMode;

static void bind_pattern(Function *, Node *, uint32_t, BindMode);
static void allocate_pattern(Function *, Node *, int);
static uint32_t named_value(Function *, Node *, const char *);
static uint32_t property_key(Function *, uint32_t);
static uint32_t unresolved_name(Function *, Node *, int);
static uint32_t closure(Function *, Node *, const char *);
static void start(Function *, Frontend *, SourceModule *, Function *, const char *,
                  size_t);
static void finish(Function *);
static uint32_t close_child(Function *, Function *, Node *);

/* Compiles a closure for a try body or catcher. */
static uint32_t try_thunk(Function *f, Node *body, const char *name, Node *param) {
  Function child;
  start(&child, f->frontend, f->module, f, name, body->start);
  child.tries = f->tries + 1;
  child.loop = f->loop;
  child.locals = param ? 1 : 0;
  ZxFunction *fn = output(&child);
  fn->arity = param ? 1 : 0;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = 255;
  if (param) {
    uint32_t value = TEMP(&child, LOCAL_GET, 0);
    if (param->kind != N_NAME && frontend_javascript(f->module)) {
      allocate_pattern(&child, param, 0);
    }
    bind_pattern(&child, param, value, BIND_LOCAL);
  }
  if (body == f->module->tree) {
    /* The module's declarations and disposal stack are already initialized. */
    statement_list(&child, body->items->next, 1);
  } else {
    block(&child, body, 0);
  }
  finish(&child);
  return close_child(f, &child, body);
}

/* Preserve a pending exception across an inline finally block. A normal
 * finally completion rethrows it, an abrupt one replaces it. */
static uint32_t pending_exception(Function *f, Node *body) {
  Function child;
  start(&child, f->frontend, f->module, f, "<pending exception>", body->start);
  child.locals = 1;
  ZxFunction *fn = output(&child);
  fn->arity = 1;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = 255;
  uint32_t error = TEMP(&child, LOCAL_GET, 0);
  EMIT(&child, RETURN, protocol(&child, 1, error));
  finish(&child);
  return close_child(f, &child, body);
}

/* A switch handles break but passes continue through to its enclosing loop.
 * Propagate transfers out of a try thunk until we reach the target function. */
static Loop *control_target(Function *f, int is_break, const char *label) {
  Loop *target = f->loop;
  while (target &&
         ((target->label_only && !label) || (target->is_switch && !is_break) ||
          (label && (!target->label || strcmp(label, target->label))))) {
    target = target->parent;
  }
  return target;
}

static void transfer(Function *f, Loop *target, int is_break) {
  if (f->tries > target->tries) {
    /* A try thunk must distinguish the destination of a labeled break or
     * continue from a transfer to the innermost enclosing loop. */
    uint32_t marker =
        protocol(f, is_break ? 3 : 4, string(f, target->label ? target->label : ""));
    EMIT(f, RETURN, marker);
  } else {
    push(is_break ? &target->breaks : &target->continues, EMIT(f, JUMP, 0));
  }
}

static void try_dispatch(Function *f, uint32_t tag, uint32_t value) {
  uint32_t c = TEMP(f, ARITH, 6, tag, number(f, 1)), skip = EMIT(f, BRANCH, c, 0);
  EMIT(f, THROW, value);
  output(f)->code[skip].args[1] = output(f)->length;
  c = TEMP(f, ARITH, 6, tag, number(f, 2));
  skip = EMIT(f, BRANCH, c, 0);
  EMIT(f, RETURN, f->tries > 0 ? protocol(f, 2, value) : value);
  output(f)->code[skip].args[1] = output(f)->length;
  for (int action = 3; action <= 4; action++) {
    c = TEMP(f, ARITH, 6, tag, number(f, action));
    skip = EMIT(f, BRANCH, c, 0);
    Loop *nearest = control_target(f, action == 3, NULL);
    for (Loop *target = f->loop; target; target = target->parent) {
      if ((!target->label && target != nearest) || (target->is_switch && action != 3)) {
        continue;
      }
      uint32_t match =
          TEMP(f, ARITH, 6, value, string(f, target->label ? target->label : ""));
      uint32_t next = EMIT(f, BRANCH, match, 0);
      transfer(f, target, action == 3);
      output(f)->code[next].args[1] = output(f)->length;
    }
    output(f)->code[skip].args[1] = output(f)->length;
  }
}

/* Diagnostics need exact token positions, but the emitted line table only
 * needs the first position in each run on one source line. Walk backwards,
 * including merged files, and keep the earliest offset of every run. Limit
 * the comparison distance so out-of-order code never scans a file per token. */
static int same_source_line(const Source *file, size_t a, size_t b) {
  size_t first = a < b ? a : b;
  size_t last = a < b ? b : a;
  return last <= file->length && last - first <= 256 &&
         !memchr(file->text + first, '\n', last - first);
}

static size_t collect_anchors(Frontend *frontend, SourceModule *module,
                              const Source *generated, struct SourceAnchor *end) {
  size_t count = 0;
  const Source *newer = NULL;
  size_t origin = 0;
  for (SourcePosition *p = frontend->arena.positions; p; p = p->previous) {
    if (p->original->text != module->source.text &&
        (!generated || p->generated != generated)) {
      continue;
    }
    for (size_t i = source_point_count(p); i;) {
      SourcePoint point = source_point(p, --i);
      if (newer != p->original || !same_source_line(newer, origin, point.origin)) {
        count++;
      }
      if (end) {
        *(end - count) = (struct SourceAnchor){point.offset, point.origin, p->original};
      }
      newer = p->original;
      origin = point.origin;
    }
  }
  return count;
}

static void source_anchors(Frontend *frontend, SourceModule *module) {
  const Source *generated = module->tree ? module->tree->source : NULL;
  module->anchored = 1;
  size_t count = collect_anchors(frontend, module, generated, NULL);
  if (count) {
    module->anchors = source_alloc(&frontend->arena, count * sizeof *module->anchors);
    module->anchor_count = count;
    collect_anchors(frontend, module, generated, module->anchors + count);
  }
}

/* Turns AT into an offset in one of the files the program came from, and gives
   that file: a merged program keeps the lines of every file it read. Support
   code before the first statement of a program has none. */
static const Source *source_origin(Frontend *frontend, SourceModule *module,
                                   size_t *at) {
  if (!module->anchored) {
    source_anchors(frontend, module);
  }
  if (!module->anchor_count) {
    return NULL;
  }
  size_t low = 0, high = module->anchor_count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (module->anchors[middle].offset <= *at) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  if (!low) {
    return NULL;
  }
  *at = module->anchors[low - 1].origin;
  return module->anchors[low - 1].file;
}

static uint32_t source_line_of(Frontend *frontend, SourceModule *module,
                               const Source *src, size_t at);

/* Lowering visits nested bodies and hoisted declarations out of source order.
   Index each complete block once, then scan at most one partial block per
   function. Keep offsets local to the module, including in import cycles. */
static uint32_t source_line(Frontend *frontend, SourceModule *module, size_t at) {
  return source_line_of(frontend, module, &module->source, at);
}

/* A file other than the module's own has no line index; its functions are few
   and the count from the start is short. */
static uint32_t source_line_of(Frontend *frontend, SourceModule *module,
                               const Source *src, size_t at) {
  enum { STRIDE = 256 };

  if (src != &module->source) {
    uint32_t line = 1;
    for (size_t i = 0; i < at && i < src->length; i++) {
      line += src->text[i] == '\n';
    }
    return line;
  }
  if (at > src->length) {
    at = src->length;
  }
  size_t block = at / STRIDE;
  if (block && !module->line_blocks) {
    size_t count = src->length / STRIDE;
    module->line_blocks = source_alloc(&frontend->arena, count * sizeof(uint32_t));
  }
  uint32_t line = 1;
  size_t first = block;
  while (first && !module->line_blocks[first - 1]) {
    first--;
  }
  if (first) {
    line = module->line_blocks[first - 1];
  }
  size_t pos = first * STRIDE;
  while (first < block) {
    for (size_t end = pos + STRIDE; pos < end; ++pos) {
      line += src->text[pos] == '\n';
    }
    module->line_blocks[first++] = line;
  }
  while (pos < at) {
    line += src->text[pos++] == '\n';
  }
  return line;
}

static uint32_t function_line(Frontend *frontend, SourceModule *module, size_t at) {
  const Source *file = source_origin(frontend, module, &at);
  return file ? source_line_of(frontend, module, file, at) : 0;
}

/* Nodes that the compiler made, or took from another module, keep the line of the code
   around them. */
static void code_at(Function *f, const Node *n) {
  if (!n || !(n->start || n->end)) {
    return;
  }
  if (n->source == &f->module->source) {
    f->code.line = source_line(f->frontend, f->module, n->start);
  } else {
    size_t at = n->start;
    const Source *file = source_origin(f->frontend, f->module, &at);
    if (file) {
      f->code.line = source_line_of(f->frontend, f->module, file, at);
    }
  }
}

static uint32_t reserve_function(Frontend *frontend) {
  ZxProgram *p = &frontend->runtime->program;
  uint32_t index = p->function_count++;
  p->functions = resize(p->functions, p->function_count, sizeof *p->functions);
  p->functions[index] = (ZxFunction){0};
  return index;
}

static void start_reserved(Function *f, Frontend *frontend, SourceModule *module,
                           Function *parent, const char *name, size_t at,
                           uint32_t index) {
  *f = (Function){
      .frontend = frontend, .module = module, .parent = parent, .index = index};
  /* Both source imports and linked images register their table bridge during
   * discovery. Lowering needs only its exports, never a parser's private tree. */
  f->lua_library = parent ? parent->lua_library : frontend->lua_tables;
  *output(f) = (ZxFunction){.name = frontend_name(frontend, name),
                            .module = module->index,
                            .source_line = function_line(frontend, module, at)};
}

static void start(Function *f, Frontend *frontend, SourceModule *module,
                  Function *parent, const char *name, size_t at) {
  start_reserved(f, frontend, module, parent, name, at, reserve_function(frontend));
}

static void finish(Function *f) {
  uint32_t value = undefined(f);
  EMIT(f, RETURN, value);
  ZxFunction *fn = output(f);
  fn->registers = f->registers;
  fn->locals = f->locals;
  fn->captures = f->ncaptures;
}

/* Use resolved symbol identity, including for anonymous temporaries. Keep
   the insertion chain in slot order so closures can emit captures once. */
static size_t location_bucket(Locations *list, Symbol *symbol) {
  uintptr_t key = (uintptr_t)symbol >> 3;
  return (key ^ (key >> 11) ^ (key >> 19)) & (list->capacity - 1);
}

static Location *find_location(Locations *list, Symbol *symbol) {
  Location *l =
      list->buckets ? list->buckets[location_bucket(list, symbol)] : list->first;
  for (; l; l = list->buckets ? l->bucket_next : l->next) {
    if (l->symbol == symbol) {
      return l;
    }
  }
  return NULL;
}

static void index_location(Locations *list, Location *l) {
  size_t i = location_bucket(list, l->symbol);
  l->bucket_next = list->buckets[i];
  list->buckets[i] = l;
}

static Location *add_location(Function *f, Locations *list, Symbol *symbol,
                              uint32_t slot) {
  Location *l = source_alloc(&f->frontend->arena, sizeof *l);
  l->symbol = symbol;
  l->slot = slot;
  if (list->last) {
    list->last->next = l;
  } else {
    list->first = l;
  }
  list->last = l;
  size_t count = ++list->count;
  if (count >= 16 && count > list->capacity) {
    if (count > SIZE_MAX / 2 / sizeof *list->buckets) {
      zx_error("source size overflow");
    }
    list->capacity = list->capacity ? 2 * list->capacity : 32;
    list->buckets =
        source_alloc(&f->frontend->arena, list->capacity * sizeof *list->buckets);
    for (Location *item = list->first; item; item = item->next) {
      index_location(list, item);
    }
  } else if (list->buckets) {
    index_location(list, l);
  }
  return l;
}

static Location *local_binding(Function *f, Symbol *symbol) {
  symbol = frontend_resolve(symbol);
  Location *l = find_location(&f->bindings, symbol);
  return l ? l : add_location(f, &f->bindings, symbol, f->locals++);
}

static uint32_t local(Function *f, Symbol *symbol) {
  return local_binding(f, symbol)->slot;
}

typedef struct {
  int kind;
  uint32_t module, slot;
} Place;

static Place location(Function *f, Symbol *symbol, Node *node) {
  symbol = frontend_resolve(symbol);
  if (!symbol) {
    source_error(node->source, node->start, "unresolved binding");
  }
  if (symbol->module) {
    return (Place){.kind = 0, .module = symbol->module->index, .slot = symbol->slot};
  }
  Location *l = find_location(&f->bindings, symbol);
  if (l) {
    return (Place){.kind = 1, .slot = l->slot};
  }
  l = find_location(&f->captures, symbol);
  if (l) {
    return (Place){.kind = 2, .slot = l->slot};
  }
  if (!f->parent) {
    source_error(node->source, node->start, "unsupported binding %s", symbol->name);
  }
  Place parent = location(f->parent, symbol, node);
  if (!parent.kind) {
    return parent;
  }
  l = add_location(f, &f->captures, symbol, f->ncaptures++);
  return (Place){.kind = 2, .slot = l->slot};
}

/* A closure compiled before a declaration can be called on either side of
 * it. Capture an initially undefined flag alongside the binding. Outside
 * loops and switches, create the flag only on a potentially early access. */
static Symbol *lexical_flag(Function *f, Symbol *s, int initializing) {
  if (!s || s->module || !s->declaration || !frontend_javascript(f->module) ||
      (s->declaration->kind != N_BIND && s->declaration->kind != N_TRY) ||
      (s->declaration->flags & F_VAR)) {
    return NULL;
  }
  for (; f; f = f->parent) {
    Location *l = find_location(&f->bindings, s);
    if (l) {
      if (!l->pending) {
        return NULL;
      }
      if (initializing) {
        /* A switch case can skip the declaration. Check the owner's control
         * flow even when a destructuring try body performs the write. */
        l->pending = f->loop && f->loop->is_switch;
      } else if (!l->ready) {
        l->ready = source_alloc(&f->frontend->arena, sizeof *l->ready);
        local(f, l->ready);
      }
      return l->ready;
    }
  }
  return NULL;
}

static uint32_t load_symbol(Function *f, Symbol *s, Node *n) {
  Place l = location(f, s, n);
  if (!l.kind) {
    return TEMP(f, GLOBAL_GET, l.module, l.slot);
  }
  return temporary(f, l.kind == 1 ? ZX_OP_LOCAL_GET : ZX_OP_CAPTURE_GET, &l.slot, 1);
}

static uint32_t symbol_guard(Symbol *symbol) {
  Symbol *s = frontend_resolve(symbol);
  return s ? s->lexical_ready : 0;
}

static void check_lexical(Function *f, Symbol *symbol, Node *use) {
  Symbol *s = frontend_resolve(symbol);
  if (!s || (use->kind == N_NAME && !strncmp(use->text, "[[Reexport", 10))) {
    return; /* The export table of a cycle can have a value that is not there yet. */
  }
  if (frontend_javascript(f->module)) {
    for (Node *p = f->pending; p; p = p->next) {
      if (p->a->kind == N_NAME && frontend_resolve(p->a->symbol) == s) {
        uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
        EMIT(f, THROW,
             TEMP(f, CALL, error,
                  string(f, "Cannot access binding before initialization")));
        return;
      }
    }
  }
  uint32_t ready;
  if (s->lexical_ready) {
    ready = TEMP(f, GLOBAL_GET, s->module->index, s->lexical_ready);
  } else {
    Symbol *flag = lexical_flag(f, s, 0);
    if (!flag) {
      return;
    }
    ready = load_symbol(f, flag, use);
  }
  uint32_t fail = EMIT(f, BRANCH, ready, 0);
  uint32_t valid = EMIT(f, JUMP, 0);
  output(f)->code[fail].args[1] = output(f)->length;
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
  EMIT(f, THROW,
       TEMP(f, CALL, error, string(f, "Cannot access binding before initialization")));
  output(f)->code[valid].args[0] = output(f)->length;
}

static uint32_t read_symbol(Function *f, Symbol *s, Node *n) {
  if (s && s->builtin == FRONTEND_GLOBAL_CONSTANT) {
    return !strcmp(s->name, "undefined")
               ? undefined(f)
               : number(f, !strcmp(s->name, "NaN") ? NAN : INFINITY);
  }
  check_lexical(f, s, n);
  return load_symbol(f, s, n);
}

static void write_symbol(Function *f, Symbol *s, uint32_t value, Node *n) {
  Place l = location(f, s, n);
  if (!l.kind) {
    EMIT(f, GLOBAL_SET, l.module, l.slot, value);
  } else {
    uint32_t args[] = {l.slot, value};
    emit_words(f, l.kind == 1 ? ZX_OP_LOCAL_SET : ZX_OP_CAPTURE_SET, args, 2);
  }
}

static uint32_t capture_cell(Function *f, Symbol *s, Node *n) {
  Place l = location(f, s, n);
  if (!l.kind) {
    source_error(n->source, n->start, "global bindings do not need captures");
  }
  return temporary(f, l.kind == 1 ? ZX_OP_CELL_LOCAL : ZX_OP_CELL_CAPTURE, &l.slot, 1);
}

static uint32_t close_child(Function *f, Function *child, Node *node) {
  Words captures = {0};
  push(&captures, child->index);
  for (Location *l = child->captures.first; l; l = l->next) {
    push(&captures, capture_cell(f, l->symbol, node));
  }
  uint32_t value = temporary(f, ZX_OP_CLOSURE, captures.data, captures.count);
  free(captures.data);
  return value;
}

static uint32_t thunk(Function *f, Node *node) {
  Function child;
  start(&child, f->frontend, f->module, f, "<binding>", node->start);
  output(&child)->result =
      frontend_kind(frontend_infer(f->frontend, node->scope, node));
  uint32_t value = expression(&child, node);
  EMIT(&child, RETURN, value);
  finish(&child);
  return close_child(f, &child, node);
}

/* The kind of a class whose parent the image's table names. */
static uint32_t class_kind(Function *f, Node *shape) {
  for (struct ClassKind *c = f->frontend->class_kinds; c; c = c->next) {
    if (c->shape == shape) {
      return c->kind;
    }
  }
  struct ClassKind *c = source_alloc(&f->frontend->arena, sizeof *c);
  *c = (struct ClassKind){shape, parents_new_kind(&f->frontend->runtime->program),
                          f->frontend->class_kinds};
  f->frontend->class_kinds = c;
  return c->kind;
}

/* A new instance of a class: its record with the class's kind, and room for the
 * fields its constructor adds. Or the class's parent, which the definition has
 * made: a function of the image hands it to the runner, which then gives it to
 * every instance by kind. */
static uint32_t class_marker(Function *f, Node *n) {
  uint32_t kind = class_kind(f, n->declaring_class);
  uint32_t value = expression(f, n->a);
  if (!strcmp(n->text, "[[ClassInstance]]")) {
    uint32_t make = TEMP(f, BUILTIN, ZX_BUILTIN_INSTANCE);
    return n->number > 0
               ? TEMP(f, CALL, make, number(f, kind), value, number(f, n->number))
               : TEMP(f, CALL, make, number(f, kind), value);
  }
  ZxProgram *p = &f->frontend->runtime->program;
  uint32_t module = f->module->index;
  uint32_t slot = p->modules[module].slots++;
  EMIT(f, GLOBAL_SET, module, slot, value);
  Function maker;
  start(&maker, f->frontend, f->module, f, "<parent>", n->start);
  maker.locals = 1;
  ZxFunction *fn = output(&maker);
  fn->arity = 1;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = 255;
  EMIT(&maker, RETURN, TEMP(&maker, GLOBAL_GET, module, slot));
  finish(&maker);
  uint32_t count = 0;
  for (Node *name = n->items; name; name = name->next) {
    count++;
  }
  uint32_t *names =
      source_alloc(&f->frontend->arena, (count ? count : 1) * sizeof *names);
  count = 0;
  for (Node *name = n->items; name; name = name->next) {
    names[count++] = frontend_name(f->frontend, name->text);
  }
  parents_add(p, kind, maker.index, 0, names, count);
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE), number(f, kind));
  return value;
}

/* An object pattern that reads no property still rejects null and undefined. */
static void require_object_coercible(Function *f, uint32_t value) {
  uint32_t nonnull =
      TEMP(f, ARITH, binary_id("!=="), value, temporary(f, ZX_OP_NULL, NULL, 0));
  uint32_t missing = EMIT(f, BRANCH, nonnull, 0);
  uint32_t absent = TEMP(f, ARITH, binary_id("==="), value, undefined(f));
  uint32_t valid = EMIT(f, BRANCH, absent, 0);
  output(f)->code[missing].args[1] = output(f)->length;
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW,
       TEMP(f, CALL, error, string(f, "Cannot destructure null or undefined")));
  output(f)->code[valid].args[1] = output(f)->length;
}

/* Copy only enumerable own properties, including symbols. Check exclusions
 * before reading the value so a destructured getter is not invoked twice. */
static uint32_t object_rest(Function *f, Node *pattern, uint32_t value,
                            const uint32_t *computed) {
  uint32_t result = temporary(f, ZX_OP_OBJECT, NULL, 0);
  /* Object(null) and Object(undefined) would silently produce empty objects. */
  require_object_coercible(f, value);
  uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
  uint32_t source = TEMP(f, CALL, box, value);
  uint32_t own = TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_KEYS);
  uint32_t keys = TEMP(f, CALL, own, source);
  uint32_t length = TEMP(f, GET, keys, string(f, "length"));
  uint32_t index = number(f, 0), one = number(f, 1), yes = TEMP(f, BOOLEAN, 1);
  uint32_t describe = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DESCRIPTOR);
  uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE);
  uint32_t top = output(f)->length;
  uint32_t more = TEMP(f, ARITH, binary_id("<"), index, length);
  uint32_t done = EMIT(f, BRANCH, more, 0);
  uint32_t key = TEMP(f, GET, keys, index);
  Words skip = {0};
  size_t entry = 0;
  for (Node *b = pattern->items; b && !(b->flags & F_REST); b = b->next, entry++) {
    uint32_t name = b->c ? computed[entry] : string(f, b->text);
    uint32_t different = TEMP(f, ARITH, binary_id("!=="), key, name);
    push(&skip, EMIT(f, BRANCH, different, 0));
  }
  uint32_t descriptor = TEMP(f, CALL, describe, source, key);
  push(&skip, EMIT(f, BRANCH, descriptor, 0));
  uint32_t enumerable = TEMP(f, GET, descriptor, string(f, "enumerable"));
  push(&skip, EMIT(f, BRANCH, enumerable, 0));
  uint32_t item = TEMP(f, GET, source, key);
  uint32_t data = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), item,
                       frontend_name(f->frontend, "enumerable"), yes,
                       frontend_name(f->frontend, "writable"), yes,
                       frontend_name(f->frontend, "configurable"), yes);
  TEMP(f, CALL, define, result, key, data);
  for (size_t i = 0; i < skip.count; i++) {
    output(f)->code[skip.data[i]].args[1] = output(f)->length;
  }
  free(skip.data);
  uint32_t next = TEMP(f, ARITH, binary_id("+"), index, one);
  EMIT(f, MOVE, index, next);
  EMIT(f, JUMP, top);
  output(f)->code[done].args[1] = output(f)->length;
  return result;
}

// Only declaration evaluation ends the temporal dead zone. The document
// host owns lexical cells for scripts, standalone cycles use a ZX flag.
static void initialize_lexical(Function *f, Symbol *s, Node *node, uint32_t value) {
  ZxModule *out = &f->frontend->runtime->program.modules[f->module->index];
  if (f->module->script) {
    s->script_initializer = out->slots++;
    EMIT(f, GLOBAL_SET, f->module->index, s->script_initializer, value);
  } else {
    write_symbol(f, s, value, node);
    if (s->lexical_ready) {
      EMIT(f, GLOBAL_SET, f->module->index, s->lexical_ready, TEMP(f, BOOLEAN, 1));
    }
  }
}

/* Both GetIterator and IteratorNext require an object before any of its
 * properties may be read. Object(x) preserves exactly the object values. */
static void iterator_object(Function *f, uint32_t value) {
  uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
  uint32_t invalid = TEMP(f, ARITH, binary_id("!=="), value, TEMP(f, CALL, box, value));
  uint32_t valid = EMIT(f, BRANCH, invalid, 0);
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW,
       TEMP(f, CALL, error, string(f, "Iterator method must return an object")));
  output(f)->code[valid].args[1] = output(f)->length;
}

/* Iterator methods receive the iterator as this and no positional args. */
static uint32_t iterator_call(Function *f, uint32_t iterator, uint32_t method,
                              int async) {
  uint32_t apply = TEMP(f, BUILTIN, ZX_BUILTIN_CALL_THIS);
  uint32_t args = temporary(f, ZX_OP_ARRAY, NULL, 0);
  uint32_t result = TEMP(f, CALL, apply, method, iterator, args);
  if (async) {
    result = await_value(f, NULL, result);
  }
  iterator_object(f, result);
  return result;
}

typedef struct {
  Symbol *symbol;
  Node *node, *private_reader;
  uint32_t object, key, receiver;
} Reference;

static Reference reference(Function *, Node *);
static void write_reference(Function *, Reference, uint32_t);

static const char *binding_name(Node *target) {
  return target && target->kind == N_NAME ? target->text : NULL;
}

/* An array pattern caches the iterator and its next method. The first slot
 * is undefined once done, including while IteratorStepValue runs. A failed
 * step never closes its own iterator, but a failed assignment must. */
static uint32_t pattern_iterator(Function *f, uint32_t value) {
  value = list_value(f, value);
  uint32_t open = TEMP(f, GET, value, well_known(f, "iterator"));
  uint32_t iterator = iterator_call(f, value, open, 0);
  uint32_t next = TEMP(f, GET, iterator, string(f, "next"));
  return TEMP(f, ARRAY, iterator, next);
}

static uint32_t pattern_step(Function *f, uint32_t record, int rest, int elision) {
  uint32_t item = rest ? temporary(f, ZX_OP_ARRAY, NULL, 0) : undefined(f);
  uint32_t slot = number(f, 0), iterator = TEMP(f, GET, record, slot);
  uint32_t exhausted = EMIT(f, BRANCH, iterator, 0);
  uint32_t next = TEMP(f, GET, record, number(f, 1));
  if (rest) {
    EMIT(f, SET, record, slot, undefined(f));
  }
  /* No code can see the list of a rest element before it is complete. */
  uint32_t append = rest ? TEMP(f, BUILTIN, ZX_BUILTIN_ITEMS_APPEND) : 0;
  uint32_t top = output(f)->length;
  /* The next element of an untouched array needs no result object. A miss
   * leaves the iterator where it was. */
  uint32_t value = TEMP(f, GUARDED, ZX_GUARD_ITER_VALUE, next, iterator);
  uint32_t missing = TEMP(f, ARITH, binary_id("==="), value, undefined(f));
  uint32_t ready = EMIT(f, BRANCH, missing, 0);
  if (!rest) {
    EMIT(f, SET, record, slot, undefined(f));
  }
  uint32_t result = iterator_call(f, iterator, next, 0);
  uint32_t done = TEMP(f, GET, result, string(f, "done"));
  uint32_t end = EMIT(f, BRANCH, TEMP(f, UNARY, 0, done), 0);
  if (rest || !elision) {
    EMIT(f, MOVE, value, TEMP(f, GET, result, string(f, "value")));
  }
  if (rest) {
    /* A rest element consumes the same iterator, without re-reading next
     * or asking the iterator for a second Symbol.iterator method. */
    output(f)->code[ready].args[1] = output(f)->length;
    TEMP(f, CALL, append, item, value);
    EMIT(f, JUMP, top);
  } else {
    EMIT(f, SET, record, slot, iterator);
    output(f)->code[ready].args[1] = output(f)->length;
    if (!elision) {
      EMIT(f, MOVE, item, value);
    }
  }
  output(f)->code[end].args[1] = output(f)->length;
  output(f)->code[exhausted].args[1] = output(f)->length;
  return item;
}

static void pattern_close(Function *f, uint32_t record) {
  uint32_t slot = number(f, 0), iterator = TEMP(f, GET, record, slot);
  uint32_t exhausted = EMIT(f, BRANCH, iterator, 0);
  EMIT(f, SET, record, slot, undefined(f));
  uint32_t close = TEMP(f, GET, iterator, string(f, "return"));
  uint32_t present = TEMP(f, UNARY, 0, is_nothing(f, close));
  uint32_t skip = EMIT(f, BRANCH, present, 0);
  iterator_call(f, iterator, close, 0);
  output(f)->code[skip].args[1] = output(f)->length;
  output(f)->code[exhausted].args[1] = output(f)->length;
}

/* JavaScript reads every array pattern through the iterator its value
 * provides. Typed sources index a value that is known to be an array, unless
 * a rest element collects the remaining items. */
static int iterates_pattern(Function *f, Node *p) {
  if (p->kind != N_ARRAY) {
    return 0;
  }
  Node *last = p->items;
  while (last && last->next) {
    last = last->next;
  }
  return frontend_javascript(f->module) || p->pattern_source != PATTERN_INDEX ||
         (last && (last->flags & F_REST));
}

static void bind_items(Function *, Node *, uint32_t, BindMode);

/* The try body writes through captures. Reserve slots for parameter and
 * catch patterns, keeping any cells already captured at block entry. */
static void pattern_locals(Function *f, Node *p) {
  if (p->kind == N_NAME) {
    local(f, p->symbol);
    return;
  }
  for (Node *b = p->items; b; b = b->next) {
    if (b->kind != N_EMPTY) {
      pattern_locals(f, b->a);
    }
  }
}

/* Protect reference evaluation, defaults, nested bindings and PutValue.
 * The close operation must not replace an exception already in flight. */
static void bind_array(Function *f, Node *p, uint32_t value, BindMode mode) {
  uint32_t record = pattern_iterator(f, value);
  int protect = 0;
  for (Node *b = p->items; b; b = b->next) {
    if (b->kind != N_EMPTY && (mode == BIND_ASSIGN || b->b || b->a->kind != N_NAME)) {
      protect = 1;
      break;
    }
  }
  if (!protect) {
    bind_items(f, p, record, mode);
    pattern_close(f, record);
    return;
  }
  if (mode == BIND_LOCAL) {
    pattern_locals(f, p);
    mode = BIND_CAPTURE;
  }
  Symbol *saved = source_alloc(&f->frontend->arena, sizeof *saved);
  EMIT(f, LOCAL_NEW, local(f, saved), record);
  Function child;
  start(&child, f->frontend, f->module, f, "<array pattern>", p->start);
  child.pending = f->pending;
  bind_items(&child, p, read_symbol(&child, saved, p), mode);
  finish(&child);
  uint32_t body = close_child(f, &child, p);
  uint32_t catcher = pending_exception(f, p);
  uint32_t result = TEMP(f, TRY, body, catcher, undefined(f));
  uint32_t tag = TEMP(f, GET, result, number(f, 0));
  start(&child, f->frontend, f->module, f, "<pattern close>", p->start);
  pattern_close(&child, read_symbol(&child, saved, p));
  finish(&child);
  uint32_t close = close_child(f, &child, p);
  uint32_t normal = EMIT(f, BRANCH, tag, 0);
  TEMP(f, TRY, close, catcher, undefined(f));
  EMIT(f, THROW, TEMP(f, GET, result, number(f, 1)));
  output(f)->code[normal].args[1] = output(f)->length;
  TEMP(f, CALL, close);
}

static void bind_pattern(Function *f, Node *p, uint32_t value, BindMode mode) {
  if (p->kind == N_CONDITIONAL) {
    /* A name that an eval declares or a `with` can hold. A read of the latter tests
     * once more that the object has it. */
    Node *found = p->b->kind == N_CONDITIONAL ? p->b->b : p->b;
    uint32_t other = EMIT(f, BRANCH, expression(f, p->a), 0);
    if (found->kind == N_GET) {
      write_reference(f, reference(f, found), value);
    } else {
      bind_pattern(f, found, value, mode);
    }
    uint32_t end = EMIT(f, JUMP, 0);
    output(f)->code[other].args[1] = output(f)->length;
    bind_pattern(f, p->c, value, mode);
    output(f)->code[end].args[0] = output(f)->length;
    return;
  }
  if (p->kind == N_NAME) {
    if (mode == BIND_ASSIGN) {
      write_reference(f, reference(f, p), value);
      return;
    }
    if (!p->symbol && mode == BIND_EXISTING && frontend_javascript(f->module)) {
      write_reference(f, reference(f, p), value);
      return;
    }
    if (mode == BIND_LEXICAL) {
      initialize_lexical(f, p->symbol, p, value);
      return;
    }
    if (mode == BIND_LOCAL) {
      local(f, p->symbol);
    } else if (mode == BIND_EXISTING) {
      check_lexical(f, p->symbol, p);
    }
    write_symbol(f, p->symbol, value, p);
    if (mode == BIND_LOCAL || mode == BIND_CAPTURE) {
      Symbol *flag = lexical_flag(f, frontend_resolve(p->symbol), 1);
      if (flag) {
        write_symbol(f, flag, TEMP(f, BOOLEAN, 1), p);
      }
    }
    return;
  }
  if (iterates_pattern(f, p)) {
    bind_array(f, p, value, mode);
    return;
  }
  if (p->kind == N_OBJECT && (!p->items || frontend_javascript(f->module))) {
    require_object_coercible(f, value);
  }
  bind_items(f, p, value, mode);
}

static void bind_items(Function *f, Node *p, uint32_t value, BindMode mode) {
  /* Pull the prefix in order, interleaving its defaults with iterator steps.
   * Only the remaining elements are materialized into the fresh rest array. */
  int protocol = iterates_pattern(f, p);
  /* A rest element leaves out the converted computed keys before it. */
  size_t entries = 0;
  for (Node *b = p->items; b; b = b->next) {
    entries++;
  }
  uint32_t *computed = resize(NULL, entries ? entries : 1, sizeof *computed);
  size_t i = 0;
  for (Node *b = p->items; b; b = b->next, i++) {
    // A computed key is converted once, before its target is resolved.
    if (b->c) {
      computed[i] = property_key(f, expression(f, b->c));
    }
    // Resolve a property target once, before reading its source or default.
    int member = b->a && (b->a->kind == N_GET || b->a->kind == N_INDEX);
    Reference destination = {0};
    if (member) {
      destination = reference(f, b->a);
    }
    uint32_t item;
    if (protocol) {
      item = pattern_step(f, value, b->flags & F_REST, b->kind == N_EMPTY);
    } else if (b->kind == N_EMPTY) {
      continue;
    } else if (b->flags & F_REST) {
      item = object_rest(f, p, value, computed);
    } else {
      uint32_t key = p->kind == N_ARRAY ? number(f, i)
                     : b->c             ? computed[i]
                                        : string(f, b->text);
      item = property_read(f, value, key, 0);
      if (b->pattern_source == PATTERN_OWN && !f->lua_library) {
        note_own_read(f, item);
      }
    }
    if (b->kind == N_EMPTY) {
      continue;
    }
    if (b->b) {
      uint32_t absent = undefined(f), condition = TEMP(f, ARITH, 6, item, absent),
               skip = EMIT(f, BRANCH, condition, 0);
      uint32_t initial = named_value(f, b->b, binding_name(b->a));
      EMIT(f, MOVE, item, initial);
      output(f)->code[skip].args[1] = output(f)->length;
    }
    if (member) {
      write_reference(f, destination, item);
    } else {
      bind_pattern(f, b->a, item, mode);
    }
  }
  free(computed);
}

/* The existing lambda marker records that a function has no [[Construct]]. */
static const char *lambda_name(Function *f, const char *name) {
  size_t size = strlen(name) + sizeof "<lambda>";
  char *marked = source_alloc(&f->frontend->arena, size);
  snprintf(marked, size, "<lambda>%s", name);
  return marked;
}

/* A function expression can be constructed in typed code too. Arrows, methods and
 * asynchronous functions cannot. */
static int constructible(const Node *function) {
  return (function->flags & F_CONSTRUCT) ||
         ((function->flags & F_ORDINARY_FUNCTION) &&
          !(function->flags & (F_ARROW | F_ASYNC | F_GENERATOR)));
}

/* The function of the class expression N, which can stand in a scope of its own. */
static Node *class_function(Node *n) {
  if (n->kind == N_FUNCTION) {
    return n->flags & F_CLASS ? n : NULL;
  }
  if (n->kind != N_CALL || n->a->kind != N_FUNCTION || n->a->start != n->start ||
      n->a->a->kind != N_BLOCK) {
    return NULL;
  }
  for (Node *part = n->a->a->items; part; part = part->next) {
    Node *value = part->kind == N_VARIABLES && part->items ? part->items->b
                  : part->kind == N_RETURN                 ? part->a
                                                           : NULL;
    if (value && value->kind == N_FUNCTION && (value->flags & F_CLASS)) {
      return value;
    }
  }
  return NULL;
}

/* An anonymous function takes the name of the binding or property
 * it initializes. An arrow or method keeps the lambda marker that leaves it
 * without a prototype, followed by that name. Bindings the compiler made for
 * itself, written in double brackets, name nothing. */
static uint32_t bind_name(Function *f, Node *value, const char *name) {
  /* Typed classes use plain factories. Preserve the constructor metadata
   * even when the factory has no argument wrapper. */
  if (value && name && value->kind == N_FUNCTION && (value->flags & F_CLASS) &&
      !frontend_javascript(f->module) && !value->text) {
    uint32_t constructor = closure(f, value, name);
    uint32_t key = string(f, "prototype");
    uint32_t desc =
        TEMP(f, OBJECT, frontend_name(f->frontend, "writable"), TEMP(f, BOOLEAN, 0));
    TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE), constructor, key, desc);
    return constructor;
  }
  Node *factory =
      value && name && strncmp(name, "[[", 2) ? class_function(value) : NULL;
  if (factory && (!factory->text || !strncmp(factory->text, "[[", 2))) {
    factory->text = name;
  }
  if (!value || !name || !strncmp(name, "[[", 2) || value->kind != N_FUNCTION) {
    return expression_value(f, value);
  }
  if (value->flags & F_CLASS) {
    return closure(f, value, value->text ? value->text : name);
  }
  if (value->text && !(value->flags & F_ARROW)) {
    /* A named expression keeps its own binding name. */
    return closure(f, value, value->text);
  }
  if (value->text) {
    return expression_value(f, value);
  }
  if (constructible(value) || (value->flags & F_GENERATOR)) {
    return closure(f, value, name);
  }
  return closure(f, value, lambda_name(f, name));
}

/* The name of a member whose key is known now, else NULL. */
static const char *fixed_member_name(Function *f, const MemberName *member) {
  const char *text = member->text, *end = "";
  Node *key = member->source;
  if (key) {
    int symbol =
        key->kind == N_GET && frontend_builtin(key) == ZX_BUILTIN_WELL_KNOWN_SYMBOL;
    Type *type = key->kind == N_NAME && !frontend_javascript(f->module)
                     ? frontend_infer(f->frontend, key->scope, key)
                     : NULL;
    text = symbol || key->kind == N_STRING ? key->text
           : type && type->kind == TYPE_LITERAL && frontend_kind(type) == ZX_STRING
               ? type->name
               : NULL;
    if (!text) {
      return NULL;
    }
    if (symbol) {
      size_t size = strlen(text) + sizeof "[Symbol.";
      char *named = source_alloc(&f->frontend->arena, size);
      snprintf(named, size, "[Symbol.%s", text);
      text = named;
      end = "]";
    }
  }
  size_t size = strlen(member->prefix) + strlen(text) + strlen(end) + 1;
  char *name = source_alloc(&f->frontend->arena, size);
  snprintf(name, size, "%s%s%s", member->prefix, text, end);
  return name;
}

/* SetFunctionName for a member whose key is known only when it is defined. A class
 * keeps the name that a static member of its own gave it. */
static void name_by_key(Function *f, uint32_t fn, const MemberName *member,
                        int is_class) {
  uint32_t key = member->key->member_name->value, own = 0;
  if (is_class) {
    uint32_t unnamed = TEMP(f, ARITH, binary_id("==="),
                            TEMP(f, GET, fn, string(f, "name")), string(f, ""));
    own = EMIT(f, BRANCH, unnamed, 0);
  }
  uint32_t name = TEMP(f, MOVE, string(f, ""));
  uint32_t kind = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), key);
  uint32_t symbol = TEMP(f, ARITH, binary_id("==="), kind, string(f, "symbol"));
  uint32_t plain = EMIT(f, BRANCH, symbol, 0);
  uint32_t join = TEMP(f, BUILTIN, ZX_BUILTIN_JOIN);
  uint32_t text = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_KEY_DESCRIPTION), key);
  uint32_t described = EMIT(f, BRANCH, TEMP(f, UNARY, 0, is_nothing(f, text)), 0);
  EMIT(f, MOVE, name,
       TEMP(f, CALL, join, TEMP(f, CALL, join, string(f, "["), text), string(f, "]")));
  output(f)->code[described].args[1] = output(f)->length;
  uint32_t done = EMIT(f, JUMP, 0);
  output(f)->code[plain].args[1] = output(f)->length;
  EMIT(f, MOVE, name, TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_STRING), key));
  output(f)->code[done].args[0] = output(f)->length;
  if (*member->prefix) {
    name = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_JOIN), string(f, member->prefix),
                name);
  }
  uint32_t desc = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), name,
                       frontend_name(f->frontend, "configurable"), TEMP(f, BOOLEAN, 1));
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE), fn, string(f, "name"),
       desc);
  if (is_class) {
    output(f)->code[own].args[1] = output(f)->length;
  }
}

static uint32_t named_value(Function *f, Node *value, const char *name) {
  const MemberName *member = value ? value->member_name : NULL;
  if (!member || !member->text) {
    return value && member ? expression(f, value) : bind_name(f, value, name);
  }
  Node *factory = class_function(value);
  int unnamed =
      factory ? !factory->text || !strncmp(factory->text, "[[", 2)
              : value->kind == N_FUNCTION && (!value->text || (value->flags & F_ARROW));
  if (!unnamed) {
    return expression_value(f, value);
  }
  const char *fixed = fixed_member_name(f, member);
  uint32_t fn = bind_name(f, value, fixed ? fixed : "");
  if (!fixed) {
    name_by_key(f, fn, member, factory != NULL);
  }
  return fn;
}

/* A generator captures its own function identity. Its public binding may be
 * reassigned, and the prototype is looked up afresh on each invocation. */
static uint32_t generator_function(Function *f, Symbol *self, uint32_t fn, Node *node) {
  uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  const char *family =
      node->a->flags & F_ASYNC ? "AsyncGeneratorFunction" : "GeneratorFunction";
  uint32_t parent = TEMP(f, CALL, get, string(f, family));
  uint32_t set = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_SET_PROTOTYPE);
  TEMP(f, CALL, set, fn, parent);
  uint32_t create = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_CREATE);
  uint32_t base = TEMP(f, CALL, get, string(f, self->name));
  uint32_t prototype = TEMP(f, CALL, create, base);
  uint32_t desc = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), prototype,
                       frontend_name(f->frontend, "writable"), TEMP(f, BOOLEAN, 1));
  uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE);
  TEMP(f, CALL, define, fn, string(f, "prototype"), desc);
  write_symbol(f, self, fn, node);
  return fn;
}

static uint32_t generator_instance(Function *f, Node *at, uint32_t instance) {
  uint32_t self = read_symbol(f, f->generator, at);
  uint32_t prototype = TEMP(f, GET, self, string(f, "prototype"));
  uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
  uint32_t primitive =
      TEMP(f, ARITH, binary_id("!=="), TEMP(f, CALL, box, prototype), prototype);
  uint32_t ready = EMIT(f, BRANCH, primitive, 0);
  uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  EMIT(f, MOVE, prototype, TEMP(f, CALL, get, string(f, f->generator->name)));
  output(f)->code[ready].args[1] = output(f)->length;
  uint32_t set = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_SET_PROTOTYPE);
  return TEMP(f, CALL, set, instance, prototype);
}

/* Whether lists, texts, numbers or booleans have every method of a structural type. */
static int builtin_supplies(const Type *type) {
  static const int kinds[] = {ZX_ARRAY, ZX_STRING, ZX_NUMBER, ZX_BOOLEAN};
  for (Symbol *field = type->properties; field; field = field->next) {
    if (frontend_kind(field->type) != ZX_FUNCTION && strcmp(field->name, "length") &&
        !frontend_numeric_member_name(field->name)) {
      return 0;
    }
  }
  Frontend scratch = {0};
  int supplied = 0;
  for (size_t i = 0; i < sizeof kinds / sizeof *kinds && !supplied; i++) {
    Type *value = frontend_primitive(&scratch, kinds[i]);
    supplied = 1;
    for (Symbol *field = type->properties; field && supplied; field = field->next) {
      supplied = field->optional || !strcmp(field->name, "length") ||
                 frontend_numeric_member_name(field->name) ||
                 frontend_primitive_member(&scratch, NULL, value, field->name);
    }
  }
  source_free(&scratch.arena);
  return supplied;
}

/* Structural types can be implemented by values with different ZX tags.
 * In particular, a tuple and an object can supply the same indexed fields. */
static int signature_kind(Type *type) {
  if (type && type->kind == TYPE_UNION) {
    int a = signature_kind(type->element), b = signature_kind(type->result);
    return a == b ? a : TYPE_UNKNOWN;
  }
  if (type && type->kind == ZX_OBJECT && type->properties && !type->library_name &&
      !type->element && !type->symbol_index) {
    for (Symbol *field = type->properties; field; field = field->next) {
      if (!field->optional && strcmp(field->name, "length") &&
          strcmp(field->name, "toString") &&
          !frontend_numeric_member_name(field->name)) {
        return builtin_supplies(type) ? TYPE_UNKNOWN : ZX_OBJECT;
      }
    }
    return TYPE_UNKNOWN;
  }
  return frontend_empty_structure(type) ? TYPE_UNKNOWN : frontend_kind(type);
}

/* A declared TypeScript number or boolean result is a typed f64 or bool. A
 * returned value of another type fails where it leaves the function, as a
 * typed parameter does where it enters. An inferred result stays dynamic:
 * TypeScript infers boolean for `record[key]` that may be undefined. */
static unsigned result_kind(Function *f, Node *node, Type *type) {
  if (node->flags & F_ASYNC) {
    return ZX_RESULT_ASYNC;
  }
  int kind = signature_kind(type->result);
  if (frontend_javascript(f->module) || (node->flags & (F_GENERATOR | F_CLASS)) ||
      !node->annotation) {
    return kind;
  }
  return kind == ZX_NUMBER    ? ZX01_TYPED_TAG | ZX01_F64
         : kind == ZX_BOOLEAN ? ZX01_TYPED_TAG | ZX01_BOOL
                              : (unsigned)kind;
}

/* The Function constructor parses its own source. Its caller's strictness
 * does not extend across that boundary. Inner directives and methods of a
 * class still establish strict code for their nested closures. */
static int function_mode(Function *f) {
  for (; f; f = f->parent) {
    if (!f->function) {
      continue;
    }
    if (f->function->flags & F_STRICT_BODY) {
      return F_STRICT_BODY;
    }
    if (f->function->flags & F_DYNAMIC_FUNCTION) {
      return F_DYNAMIC_FUNCTION;
    }
  }
  return 0;
}

/* OrdinaryCallBindThis runs once, before any default parameter or captured
 * arrow reads the receiver. Object preserves identity for object arguments. */
static uint32_t global_receiver(Function *f, uint32_t value) {
  uint32_t supplied = EMIT(f, BRANCH, is_nothing(f, value), 0);
  Function *realm = f;
  while (realm && !realm->realm) {
    realm = realm->parent;
  }
  EMIT(f, MOVE, value,
       realm ? load_symbol(f, realm->realm, f->function) : host_scope(f));
  uint32_t done = EMIT(f, JUMP, 0);
  output(f)->code[supplied].args[1] = output(f)->length;
  uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
  EMIT(f, MOVE, value, TEMP(f, CALL, box, value));
  output(f)->code[done].args[0] = output(f)->length;
  return value;
}

/* Marks a sloppy function. The caller and arguments that all functions inherit are null
 * for it and throw for every other function. */
static uint32_t sloppy_mark(Function *f, Node *node, const char *name, uint32_t value) {
  Function inner = {.function = node, .parent = f};
  if ((node->flags & (F_ARROW | F_CLASS | F_ASYNC | F_GENERATOR)) ||
      (name && !strncmp(name, "<lambda>", 8)) ||
      function_mode(&inner) != F_DYNAMIC_FUNCTION) {
    return value;
  }
  uint32_t shared = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE),
           key = TEMP(f, CALL, shared, string(f, "SloppyFunctions"));
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_STATE_SET), value, key,
       string(f, "Function"), TEMP(f, BOOLEAN, 1));
  return value;
}

/* Allocate each hoisted cell before creating any nested closures. A redeclared
 * parameter already owns a cell in the parameter list. The hidden ones of an eval's
 * variables come FIRST, as the eval can be in a parameter. */
static void hoisted_cells(Function *f, Node *fn, int first) {
  if (fn->a->kind != N_BLOCK) {
    return;
  }
  for (Symbol *s = fn->scope->symbols; s; s = s->next) {
    int hidden = !strncmp(s->name, "[[ready ", 8) || !strncmp(s->name, "[[value ", 8) ||
                 !strncmp(s->name, "[[given ", 8);
    if (!s->is_type && !s->module && !s->alias && (s->declaration->flags & F_VAR) &&
        hidden == first) {
      uint32_t slot = local(f, s), value = undefined(f);
      EMIT(f, LOCAL_NEW, slot, value);
    }
  }
}

#include "tail_call.h"

static uint32_t closure(Function *f, Node *node, const char *name) {
  Function child;
  const char *apart = name ? strchr(name, '\x1f') : NULL;
  if (apart) { /* The frame of a generator told variables of one name apart. */
    name = source_text(&f->frontend->arena, name, (size_t)(apart - name));
  }
  /* Generators get a prototype explicitly in generator_function, but like
   * methods they have no [[Construct]], even after a prototype change. */
  if (name && (node->flags & F_GENERATOR)) {
    name = lambda_name(f, name);
  }
  int reserved = node->direct_ready == DIRECT_RESERVED;
  start_reserved(
      &child, f->frontend, f->module, f, name ? name : "<lambda>", node->start,
      reserved ? node->target.function_index : reserve_function(f->frontend));
  child.function = node;
  Type *type = frontend_infer(f->frontend, node->scope, node);
  if (node->flags & F_GENERATOR) {
    child.generator = source_alloc(&f->frontend->arena, sizeof *child.generator);
    child.generator->name = node->a->flags & F_ASYNC ? "AsyncGenerator" : "Generator";
    uint32_t slot = local(f, child.generator);
    EMIT(f, LOCAL_NEW, slot, undefined(f));
  }
  Symbol *own = type->takes_arguments ? node->scope->arguments : NULL;
  Symbol *callee = NULL;
  if (own && own->links &&
      (own->links->items || needs_arguments_object(f->module, node, own))) {
    callee = source_alloc(&f->frontend->arena, sizeof *callee);
    callee->name = "[[callee]]";
    uint32_t slot = local(f, callee);
    EMIT(f, LOCAL_NEW, slot, undefined(f));
  }
  uint32_t arity = 0;
  for (Node *p = node->items; p; p = p->next) {
    if (p->a->kind == N_NAME) {
      local(&child, p->a->symbol);
    } else {
      child.locals++;
    }
    arity++;
  }
  /* An unobserved arguments object need never exist. The wrapper copies the
     rest suffix directly to the final formal parameter, including for methods. */
  int direct_rest = type->rest && !type->takes_arguments;
  if (own) {
    local(&child, own);
    arity++;
  }
  ZxFunction *fn = output(&child);
  fn->arity = arity;
  fn->parameters = resize(NULL, arity ? arity : 1, 1);
  fn->result = result_kind(f, node, type);
  if ((node->flags & (F_ASYNC | F_GENERATOR)) == F_ASYNC &&
      f->module->javascript_promise &&
      !(node->a->kind == N_BLOCK ? returns_primitives(node->a)
                                 : primitive_result(node->a))) {
    /* The result's "then" is looked up once every finally block has run and
     * outside the function's own handlers. */
    TEMP(&child, CALL, TEMP(&child, BUILTIN, ZX_BUILTIN_TASK_FINISH),
         promise_export(&child, "resolve"));
  }
  Node *allocation = parse_class_receiver(node);
  if (allocation) {
    allocate_pattern(&child, allocation->items->a, 0);
    statement(&child, allocation, 0);
  }
  Symbol *self = type->receiver && (node->flags & F_NEW_TARGET)
                     ? frontend_find(node->scope, "this", 0)
                     : NULL;
  self = self && self->scope == node->scope && self->declaration == node ? self : NULL;
  int convert_this = type->receiver && !(node->flags & (F_ARROW | F_CLASS)) &&
                     function_mode(&child) == F_DYNAMIC_FUNCTION;
  if (self) {
    uint32_t both = TEMP(&child, LOCAL_GET, 0), slot = local(&child, self);
    uint32_t receiver = TEMP(&child, GET, both, number(&child, 0));
    if (convert_this) {
      receiver = global_receiver(&child, receiver);
    }
    EMIT(&child, LOCAL_NEW, slot, receiver);
    EMIT(&child, LOCAL_SET, 0, TEMP(&child, GET, both, number(&child, 1)));
  } else if (convert_this && !(node->flags & F_NEW_TARGET)) {
    uint32_t receiver = TEMP(&child, LOCAL_GET, 0);
    EMIT(&child, LOCAL_SET, 0, global_receiver(&child, receiver));
  }
  if (type->takes_arguments) {
    if (!callee && needs_arguments_object(f->module, node, own)) {
      uint32_t list = TEMP(&child, LOCAL_GET, arity - 1);
      EMIT(&child, LOCAL_SET, arity - 1,
           TEMP(&child, CALL,
                library_export(&child, f->module->javascript_arguments,
                               "argumentsObject"),
                list));
    }
  }
  if (keeps_parameters(&child, type, own) && !allocation) {
    child.entry = output(&child)->length + 1;
  }
  hoisted_cells(&child, node, 1);
  size_t i = 0;
  for (Node *p = node->items; p; p = p->next, i++) {
    Type *parameter =
        type->receiver && !i ? type->receiver : type->parameters[i - !!type->receiver];
    output(&child)->parameters[i] =
        (unsigned char)parameter_kind(f->module, p, parameter, !i && type->receiver);
    uint32_t value = TEMP(&child, LOCAL_GET, i);
    if ((p->flags & F_REST) && !direct_rest) {
      /* The wrapper places the original argument list in its final slot.
       * Keep it intact for explicit uses of arguments in the same function. */
      uint32_t supplied =
          type->takes_arguments ? TEMP(&child, LOCAL_GET, arity - 1) : value;
      uint32_t from = TEMP(&child, BUILTIN, ZX_BUILTIN_ARRAY_FROM);
      value = TEMP(&child, CALL, from, supplied);
      size_t fixed = i - !!type->receiver;
      if (fixed) {
        value = TEMP(&child, METHOD, value, frontend_name(f->frontend, "slice"),
                     number(&child, fixed));
      }
      EMIT(&child, LOCAL_SET, i, value);
    }
    if (p->b) {
      uint32_t absent = undefined(&child),
               condition = TEMP(&child, ARITH, 6, value, absent),
               skip = EMIT(&child, BRANCH, condition, 0);
      /* JavaScript module construction supplies new.target via Reflect.construct.
       * Reject ordinary calls before evaluating user parameter defaults. */
      if (!i && type->receiver && (node->flags & F_CLASS) &&
          frontend_javascript(f->module) && !f->module->script) {
        uint32_t error = TEMP(&child, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
        EMIT(&child, THROW,
             TEMP(&child, CALL, error,
                  string(&child, "Class constructor requires new")));
        output(&child)->code[skip].args[1] = output(&child)->length;
        continue;
      }
      child.pending = p;
      value = named_value(&child, p->b, binding_name(p->a));
      child.pending = NULL;
      EMIT(&child, LOCAL_SET, i, value);
      output(&child)->code[skip].args[1] = output(&child)->length;
      value = TEMP(&child, LOCAL_GET, i);
    }
    if (p->a->kind != N_NAME) {
      bind_pattern(&child, p->a, value, BIND_LOCAL);
    }
  }
  if (callee) {
    uint32_t list = TEMP(&child, LOCAL_GET, arity - 1);
    uint32_t links = expression(&child, own->links);
    uint32_t object =
        TEMP(&child, CALL,
             library_export(&child, f->module->javascript_arguments, "linkedArguments"),
             list, links, read_symbol(&child, callee, node));
    EMIT(&child, LOCAL_SET, arity - 1, object);
  }
  if (type->takes_arguments || type->rest) {
    output(&child)->parameters[arity - 1] = ZX_ARRAY;
  }
  if (node->a->kind == N_BLOCK) {
    hoisted_cells(&child, node, 0);
    Node body = *node->a;
    if (allocation) {
      body.items = allocation->next;
    }
    block(&child, &body, 0);
  } else {
    if (child.entry && has_tail_call(&child, node->a)) {
      tail_value(&child, node->a);
    } else {
      uint32_t value = expression(&child, node->a);
      EMIT(&child, RETURN, value);
    }
  }
  finish(&child);
  uint32_t raw = close_child(f, &child, node);
  /* A capture-free definition can be called directly by id: the runtime
     rebuilds its closure from the function table alone. Async and generator
     bodies carry a special result or wrapper the direct path would skip, and
     JavaScript argument counts are not checked, so only typed source with an
     exact call shape qualifies. */
  if (reserved && child.ncaptures) {
    zx_error("%s: a function of the module captures a local", f->module->path);
  }
  node->target.function_index = child.index;
  node->direct_ready = child.ncaptures == 0 &&
                       !(node->flags & (F_ASYNC | F_GENERATOR)) &&
                       !frontend_javascript(f->module);
  /* In JavaScript a callee can flow through a variable without a static
   * signature. TypeScript methods with optional parameters can also be
   * called indirectly, including via the iterator protocol. */
  if (!type->receiver && !type->takes_arguments && !type->rest &&
      (!type->arity ||
       (!frontend_javascript(f->module) && type->required == type->arity))) {
    return child.generator ? generator_function(f, child.generator, raw, node)
                           : sloppy_mark(f, node, name, raw);
  }
  size_t length = 0;
  for (Node *p = type->receiver ? node->items->next : node->items;
       p && !p->b && !(p->flags & F_REST); p = p->next) {
    length++;
  }
  uint32_t wrapper = TEMP(f, BUILTIN, ZX_BUILTIN_FUNCTION_WRAP),
           receiver = number(f, self ? 4
                                : (node->flags & F_NEW_TARGET) && type->receiver
                                    ? 2
                                    : !!type->receiver),
           arguments = number(f, direct_rest ? ZX_WRAP_REST
                                             : type->takes_arguments || type->rest),
           size = number(f, length);
  uint32_t wrapped = TEMP(f, CALL, wrapper, raw, receiver, arguments, size);
  if ((node->flags & F_CLASS) && frontend_javascript(f->module)) {
    /* Class constructors retain their original, non-writable prototype. */
    uint32_t key = string(f, "prototype");
    uint32_t proto = TEMP(f, GET, wrapped, key);
    uint32_t desc = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), proto,
                         frontend_name(f->frontend, "writable"), TEMP(f, BOOLEAN, 0));
    uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE);
    TEMP(f, CALL, define, wrapped, key, desc);
  }
  if (child.generator) {
    wrapped = generator_function(f, child.generator, wrapped, node);
  }
  if (callee) {
    write_symbol(f, callee, wrapped, node);
  }
  return sloppy_mark(f, node, name, wrapped);
}

/* Typed source constructs with a plain call, and its factories need not be
 * constructors. JavaScript calls a constructor it imports from typed source,
 * by name or through the module namespace, the same way. */
static int typed_import(Node *callee) {
  Symbol *symbol = callee->kind == N_GET ? namespace_export(callee)
                   : callee->kind == N_NAME && callee->symbol
                       ? frontend_resolve(callee->symbol)
                       : NULL;
  return symbol && symbol->module &&
         !frontend_javascript_source(&symbol->module->source);
}

/* A namespace import is an object of aliases for the module's exports. */
static Symbol *namespace_export(Node *member) {
  if (member->a->kind != N_NAME || !member->a->symbol) {
    return NULL;
  }
  Symbol *symbol = frontend_resolve(member->a->symbol);
  Node *exports = symbol->declaration ? symbol->declaration->b : NULL;
  if (!exports || exports->kind != N_OBJECT) {
    return NULL;
  }
  for (Node *item = exports->items; item; item = item->next) {
    if (item->kind == N_PROPERTY && item->a && item->a->kind == N_NAME &&
        item->a->symbol && !strncmp(item->a->text, "[[Namespace", 11) &&
        !strcmp(item->text, member->text)) {
      return frontend_resolve(item->a->symbol);
    }
  }
  return NULL;
}

static Reference reference(Function *f, Node *n) {
  if (n->kind == N_CAST) {
    return reference(f, n->a);
  }
  if (chain_optional(n)) {
    source_error(n->source, n->start,
                 "TS2779: optional chaining cannot be an assignment target");
  }
  Reference ref = {.node = n};
  if (n->kind == N_NAME) {
    /* JavaScript reports a name it cannot resolve when the reference is used. */
    if (!n->symbol && !frontend_javascript(f->module)) {
      source_error(n->source, n->start, "TS2304: unknown binding %s", n->text);
    }
    ref.symbol = n->symbol;
    return ref;
  }
  if (n->kind == N_GET || n->kind == N_INDEX) {
    ref.object = expression(f, n->a);
    ref.private_reader = private_lookup(n);
    if (n->kind == N_INDEX) {
      /* ToPropertyKey converts an object key with its methods. */
      Type *key = frontend_infer(f->frontend, n->b->scope, n->b);
      if (!key || (key->kind != TYPE_SYMBOL && frontend_kind(key) != ZX_NUMBER)) {
        note_conversion(f, n->b);
      }
    }
    ref.key = n->kind == N_GET ? string(f, n->text) : expression(f, n->b);
    if (n->c) {
      ref.receiver = ref.object;
      if (!ref.private_reader) {
        ref.object = super_parent(f, n); /* Reads and writes require it. */
      }
    }
    return ref;
  }
  source_error(n->source, n->start, "unsupported assignment target");
}

/* Computed binding and definition keys must not consult descriptor fields
 * inherited from Object.prototype while converting the original value. */
static uint32_t property_key(Function *f, uint32_t key) {
  uint32_t convert = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  return TEMP(f, CALL, convert, string(f, "PropertyKey"), key);
}

/* The document if the program shows a page, otherwise undefined. The host knows. */
static uint32_t shown_page(Function *f) {
  uint32_t shown = TEMP(f, BOOLEAN, 1);
  uint32_t document =
      TEMP(f, NATIVE, frontend_string(f->frontend, "html.document", 13));
  return TEMP(f, CALL, document, shown);
}

/* Whether S can be missing here: a name of the page in code that asks whether there is
 * one, as libraries do to learn where they run. A question about another name is only
 * about that name, and code that uses the page without asking needs its page. */
static int page_question(Function *f, const Symbol *s) {
  if (!frontend_page_name(s) || f->module->asks_page) {
    return f->module->asks_page && frontend_page_name(s);
  }
  int asked = 0;
  for (struct PageName *at = f->module->page_names; at; at = at->next) {
    if (at->used && !at->asked) {
      return 0;
    }
    asked |= at->asked && !strcmp(at->name, s->name);
  }
  return asked;
}

static uint32_t missing_name(Function *f, Node *n) {
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
  EMIT(f, THROW, TEMP(f, CALL, error, string(f, n->text)));
  return undefined(f);
}

/* Gives the undeclared name N the global object, if code can add names to that. */
static void find_global(Function *f, Node *n) {
  if (n->a || !f->frontend->global_names || !frontend_javascript(f->module) ||
      f->module->script || (f->module->tree->flags & F_WEB_SCRIPT) ||
      !strcmp(n->text, "super")) {
    return;
  }
  n->a = source_node(n->source, N_NAME, n->start);
  n->a->text = "globalThis";
  n->a->scope = f->frontend->builtins;
  n->a->symbol = frontend_find(n->a->scope, n->a->text, 0);
}

/* A name that the program does not declare. The global object can have it: then this
 * gives its value, or without an error undefined when TESTED. */
static uint32_t unresolved_name(Function *f, Node *n, int tested) {
  find_global(f, n);
  if (!n->a) {
    return tested ? undefined(f) : missing_name(f, n);
  }
  uint32_t key = string(f, n->text), result = undefined(f);
  uint32_t global = n->a->text && !strcmp(n->a->text, "globalThis")
                        ? host_scope(f)
                        : expression(f, n->a);
  if (tested) {
    EMIT(f, MOVE, result, property_read(f, global, key, 0));
  } else {
    uint32_t absent = EMIT(f, BRANCH, property_read(f, global, key, 1), 0);
    EMIT(f, MOVE, result, property_read(f, global, key, 0));
    uint32_t found = EMIT(f, JUMP, 0);
    output(f)->code[absent].args[1] = output(f)->length;
    missing_name(f, n);
    output(f)->code[found].args[0] = output(f)->length;
    return result;
  }
  return result;
}

/* Evaluate the receiver once. A simple private write checks the brand after
 * the RHS, while a compound assignment needs the slot for its initial read. */
static void private_reference(Function *f, Reference *ref) {
  if (ref->private_reader) {
    ref->object = TEMP(f, CALL, expression(f, ref->private_reader), ref->object);
    ref->private_reader = NULL;
  }
}

static uint32_t read_reference(Function *f, Reference *ref) {
  private_reference(f, ref);
  if (ref->node->kind == N_NAME && !ref->symbol) {
    return unresolved_name(f, ref->node, 0);
  }
  if (frontend_javascript(f->module) && ref->node->kind == N_INDEX &&
      ref->node->b->kind != N_NUMBER && ref->node->b->kind != N_STRING) {
    /* GetValue rejects null bases before coercion and caches the key for
     * PutValue. Simple assignments defer conversion until after the RHS. */
    uint32_t convert = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
    ref->key = TEMP(f, CALL, convert, string(f, "PropertyKey"), ref->key, ref->object);
  }
  Reference r = *ref;
  if (r.node->c) {
    if (!private_lookup(r.node)) {
      require_super(f, r.object);
    }
    return accessor_read(f, r.node, r.object, r.key, r.receiver);
  }
  if (r.symbol) {
    return read_symbol(f, r.symbol, r.node);
  }
  uint32_t value = property_read(f, r.object, r.key, 0);
  note_own_member(f, r.node, value);
  return value;
}

/* Strictness follows the parser's per-source rule: modules are strict and
 * plain scripts become strict through a top-level directive prologue. Writes
 * to a function expression's immutable self binding use the same rule. */
static int strict_javascript(SourceModule *module) {
  /* A web script's entry already carries the parsed directive prologue. */
  if (!frontend_javascript(module) || (module->tree->flags & F_WEB_SCRIPT)) {
    return 0;
  }
  size_t length = strlen(module->source.path);
  if (length >= 4 && !strcmp(module->source.path + length - 4, ".mjs")) {
    return 1;
  }
  Lexer look = {.source = &module->source};
  lex_next(&look);
  while (look.token.kind == TOK_STRING) {
    if (look.token.text && !strcmp(look.token.text, "use strict")) {
      return 1;
    }
    lex_next(&look);
    if (look.token.kind == TOK_STRING || token_take(&look, ";")) {
      continue;
    }
    break;
  }
  return 0;
}

/* Nested functions and compiler-generated thunks inherit strict code. */
static int strict_context(Function *f) {
  int mode = function_mode(f);
  return mode ? mode == F_STRICT_BODY : strict_javascript(f->module);
}

/* Sloppy code goes on when an object refuses a write. Only a write to undefined or
 * null throws. */
static void sloppy_write(Function *f, Reference r, uint32_t value) {
  uint32_t there = EMIT(f, BRANCH, is_nothing(f, r.object), 0);
  EMIT(f, SET, r.object, r.key, value);
  output(f)->code[there].args[1] = output(f)->length;
  uint32_t object = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT), r.object);
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_SET), object,
       member_key(f, r.node, r.key), value, r.object);
}

static void write_reference(Function *f, Reference r, uint32_t value) {
  private_reference(f, &r);
  if (r.node->kind == N_NAME && !r.symbol) {
    find_global(f, r.node);
    if (!r.node->a) {
      missing_name(f, r.node);
    } else if (strict_context(f)) {
      unresolved_name(f, r.node, 0);
    }
    if (r.node->a) {
      r.object = expression(f, r.node->a);
      r.key = string(f, r.node->text);
      if (function_mode(f) == F_DYNAMIC_FUNCTION) {
        sloppy_write(f, r, value);
      } else {
        property_write(f, r.object, r.key, value);
      }
    }
    return;
  }
  if (r.symbol) {
    /* PutValue runs after RHS evaluation, even for a non-writable global. */
    if (r.symbol->builtin == FRONTEND_GLOBAL_CONSTANT &&
        frontend_javascript(f->module)) {
      if (strict_context(f)) {
        uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
        EMIT(f, THROW,
             TEMP(f, CALL, error, string(f, "Assignment to read-only global")));
      }
      return;
    }
    if (r.symbol->alias && frontend_javascript(f->module)) {
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
      EMIT(f, THROW,
           TEMP(f, CALL, error, string(f, "Assignment to an import binding")));
      return;
    }
    check_lexical(f, r.symbol, r.node);
    Symbol *target = frontend_resolve(r.symbol);
    Node *declared = target ? target->declaration : NULL;
    if (frontend_javascript(f->module) && declared && declared->kind == N_BIND &&
        (declared->flags & F_CONST)) {
      /* Only the private name of a function expression ignores sloppy writes.
       * Ordinary const bindings throw regardless of their initial value. */
      if (declared->text && !strcmp(declared->text, "[[FunctionName]]") &&
          !strict_context(f)) {
        return;
      }
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
      EMIT(f, THROW,
           TEMP(f, CALL, error, string(f, "Assignment to constant variable")));
      return;
    }
    write_symbol(f, r.symbol, value, r.node);
  } else if (private_lookup(r.node) && (r.node->flags & F_READONLY)) {
    uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
    EMIT(f, THROW, TEMP(f, CALL, error, string(f, "Cannot assign to private method")));
  } else if (r.node->c) {
    if (!private_lookup(r.node)) {
      require_super(f, r.object);
    }
    uint32_t set = TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_SET);
    uint32_t key = member_key(f, r.node, r.key);
    uint32_t ok = TEMP(f, CALL, set, r.object, key, value, r.receiver);
    if (!private_lookup(r.node) && frontend_javascript(f->module) &&
        !strict_context(f)) {
      return;
    }
    uint32_t failed = TEMP(f, UNARY, 0, ok);
    uint32_t skip = EMIT(f, BRANCH, failed, 0);
    uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
    const char *message = private_lookup(r.node) ? "Cannot set private accessor"
                                                 : "Cannot set super property";
    EMIT(f, THROW, TEMP(f, CALL, error, string(f, message)));
    output(f)->code[skip].args[1] = output(f)->length;
  } else if (function_mode(f) == F_DYNAMIC_FUNCTION) {
    sloppy_write(f, r, value);
  } else {
    property_write(f, r.object, r.key, value);
  }
}

static int intrinsic_tag(const char *tag, int svg) {
  if (!svg && !strcmp(tag, "window")) {
    return 1;
  }

  static const struct {
    const char *name;
    int kind;
  } tags[] = {

#define X(name, kind, ...) {#name, kind},
      ELEMENTS(X)
#undef X
  };
  for (size_t i = 0; i < sizeof tags / sizeof *tags; i++) {
    if (!strcmp(tags[i].name, tag) && strcmp(tag, "each")) {
      return !svg || tags[i].kind == ELEM_SVG || tags[i].kind == ELEM_SHAPE;
    }
  }
  return 0;
}

/* An expression that renders an element can depend on the mounted host
 * (refs, sibling lookups, layout). Run it inside the render pass. */
static int renders_elements(Type *type) {
  if (!type) {
    return 0;
  }
  if (type->kind == TYPE_UNION) {
    return renders_elements(type->element) || renders_elements(type->result);
  }
  if (type->kind == ZX_ARRAY) {
    return renders_elements(type->element);
  }
  return type->kind == TYPE_ELEMENT;
}

/* Evaluate each JSX expression in source order. The first render consumes the
 * initial result and subsequent updates can still re-evaluate the binding. */
static uint32_t jsx_binding(Function *f, Node *node) {
  uint32_t fn = thunk(f, node);
  if (renders_elements(node->type)) {
    return fn;
  }
  uint32_t initial = TEMP(f, CALL, fn);
  uint32_t bind = TEMP(f, BUILTIN, ZX_BUILTIN_JSX_BINDING);
  return TEMP(f, CALL, bind, fn, initial);
}

static uint32_t jsx(Function *f, Node *n) {
  const char *tag_name = n->text;
  int preserve = (n->flags & F_JSX_ELEMENT) || frontend_jsx_runtime(f->frontend);
  int fragment = !tag_name[0];
  int intrinsic = !n->b && (fragment || strchr(n->text, ':') ||
                            (n->text[0] >= 'a' && n->text[0] <= 'z'));
  /* A component tag that makes an element takes its children as they are. */
  int element = preserve || (!intrinsic && frontend_jsx_components(f->frontend));
  int svg = !preserve && !strncmp(tag_name, "svg:", 4);
  if (svg) {
    tag_name += 4;
  }
  // The browser owns custom elements, MathML and the full SVG vocabulary
  // in an HTML document. Keep JSX validation for authored application views.
  if (!preserve && intrinsic && !fragment && !intrinsic_tag(tag_name, svg) &&
      !frontend_html_document(n->source->path)) {
    source_error(n->source, n->start,
                 "TS7026: unsupported JSX element %s without JSX.IntrinsicElements",
                 n->text);
  }
  uint32_t member = n->b ? expression(f, n->b) : 0;
  Words props = {0}, children = {0};
  int spreads = 0;
  for (Node *p = n->items; p; p = p->next) {
    if (p->flags & F_SPREAD) {
      spreads = 1;
      break;
    }
  }
  int object_op = spreads ? ZX_OP_SPREAD_OBJECT : ZX_OP_OBJECT;
  if (!element && spreads && !intrinsic && !n->a) {
    /* Explicit children take precedence. Without nested content the spread
     * may itself supply children, so initialize the default first. */
    push(&props, TEMP(f, BOOLEAN, 0));
    push(&props, string(f, "children"));
    push(&props, temporary(f, ZX_OP_ARRAY, NULL, 0));
  }
  for (Node *p = n->items; p; p = p->next) {
    if (p->flags & F_SPREAD) {
      push(&props, TEMP(f, BOOLEAN, 1));
      push(&props, expression(f, p->a));
      push(&props, undefined(f));
      continue;
    }
    const char *key = !preserve && !strcmp(p->text, "htmlFor") ? "for" : p->text;
    if (!preserve && intrinsic && frontend_jsx_event(p)) {
      static const char *const events[] = {
          "onClick",        "onKeyDown",         "onInput",           "onChange",
          "onCancel",       "onDismiss",         "onSelectionChange", "onBlur",
          "onPointerDown",  "onPointerMove",     "onPointerUp",       "onPointerCancel",
          "onPointerEnter", "onPointerLeave",    "onFrame",           "onCloseRequest",
          "onPinch",        "onWheel",           "onScroll",          "onContextMenu",
          "onSubmit",       "onDocumentKeyDown", "onClickOutside",    "onToggle",
          "onScrollPhase"};
      int valid = 0;
      for (size_t i = 0; i < sizeof events / sizeof *events; i++) {
        if (!strcmp(events[i], key)) {
          valid = 1;
        }
      }
      if (!valid) {
        source_error(p->source, p->start, "unsupported UI event %s", key);
      }
      if (!strcmp(key, "onCloseRequest") && strcmp(n->text, "window")) {
        source_error(p->source, p->start, "onCloseRequest requires a window");
      }
      if (!strcmp(key, "onFrame") && !strcmp(n->text, "window")) {
        source_error(p->source, p->start, "onFrame requires a rendered element");
      }
      if (!strcmp(key, "onChange") && strcmp(n->text, "select") &&
          !(frontend_jsx_text_control(n) && frontend_jsx_form_event(f->frontend))) {
        int supported = 0;
        if (!strcmp(n->text, "input")) {
          for (Node *a = n->items; a; a = a->next) {
            if (!strcmp(a->text, "type") && a->a->kind == N_STRING &&
                (!strcmp(a->a->text, "checkbox") || !strcmp(a->a->text, "radio") ||
                 !strcmp(a->a->text, "range"))) {
              supported = 1;
            }
          }
        }
        if (!supported) {
          source_error(p->source, p->start,
                       "onChange is supported on checkbox, radio, range and select "
                       "controls; use onInput for text editing");
        }
      }
      if (!strcmp(key, "onDismiss")) {
        int popover = 0;
        for (Node *a = n->items; a; a = a->next) {
          if (!strcmp(a->text, "popover")) {
            popover = 1;
          }
        }
        if (!popover) {
          source_error(p->source, p->start, "onDismiss requires a controlled popover");
        }
      }
      if (!strcmp(key, "onSubmit") && strcmp(n->text, "form")) {
        source_error(p->source, p->start, "onSubmit requires a form");
      }
      if (!strcmp(key, "onToggle") && strcmp(n->text, "details")) {
        source_error(p->source, p->start, "onToggle is supported on details");
      }
      if (!strcmp(key, "onCancel") && strcmp(n->text, "dialog")) {
        source_error(p->source, p->start, "onCancel is supported on dialog controls");
      }
    }
    if (spreads) {
      push(&props, TEMP(f, BOOLEAN, 0));
      push(&props, string(f, key));
    } else {
      push(&props, frontend_name(f->frontend, key));
    }
    uint32_t value = !preserve && intrinsic && strcmp(key, "ref") &&
                             !frontend_jsx_event(p) && (p->flags & F_THUNK)
                         ? jsx_binding(f, p->a)
                         : expression(f, p->a);
    push(&props, value);
  }
  int spread_children = 0;
  for (Node *c = n->a; c; c = c->next) {
    if (c->kind == N_JSX_EXPR && (c->flags & F_SPREAD)) {
      spread_children = 1;
      break;
    }
  }
  for (Node *c = n->a; c; c = c->next) {
    Node *item = c->kind == N_JSX_EXPR ? c->a : c;
    int spread = c->kind == N_JSX_EXPR && (c->flags & F_SPREAD);
    uint32_t value = spread                 ? list_value(f, expression(f, item))
                     : (n->flags & F_THUNK) ? thunk(f, item)
                     : !element && c->kind == N_JSX_EXPR ? jsx_binding(f, item)
                                                         : expression(f, item);
    push(&children, value);
    if (spread_children) {
      push(&children, TEMP(f, BOOLEAN, spread));
    }
  }
  uint32_t kids = temporary(f, spread_children ? ZX_OP_SPREAD_ARRAY : ZX_OP_ARRAY,
                            children.data, children.count);
  free(children.data);
  if (fragment) {
    return kids;
  }
  uint32_t result;
  if (element) {
    /* Store components as values. The renderer owns child evaluation, keys,
     * lifetimes and event delivery, including JSX kept in an inactive branch. */
    uint32_t tag = intrinsic ? string(f, tag_name)
                   : n->b    ? member
                             : read_symbol(f, frontend_find(n->scope, n->text, 0), n);
    uint32_t object = temporary(f, object_op, props.data, props.count);
    result = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_ELEMENT), tag, object, kids);
  } else if (!intrinsic) {
    Symbol *s = n->b ? NULL : frontend_find(n->scope, n->text, 0);
    if (!n->b && !s) {
      source_error(n->source, n->start, "unknown JSX component %s", n->text);
    }
    if (spreads && n->a) {
      push(&props, TEMP(f, BOOLEAN, 0));
      push(&props, string(f, "children"));
      push(&props, kids);
    } else if (!spreads) {
      push(&props, frontend_name(f->frontend, "children"));
      push(&props, kids);
    }
    uint32_t fn = n->b ? member : read_symbol(f, s, n);
    Type *type = n->b ? n->b->type : frontend_symbol_type(f->frontend, s);
    /* Dynamic components have unknown arity, not a zero-argument signature. */
    if (type->kind == TYPE_ANY || type->arity || type->takes_arguments) {
      uint32_t object = temporary(f, object_op, props.data, props.count);
      result = TEMP(f, CALL, fn, object);
    } else {
      result = TEMP(f, CALL, fn);
    }
  } else {
    uint32_t fn = TEMP(f, BUILTIN, ZX_BUILTIN_ELEMENT), tag = string(f, tag_name),
             object = temporary(f, object_op, props.data, props.count);
    result = TEMP(f, CALL, fn, tag, object, kids);
  }
  free(props.data);
  return result;
}

static uint32_t native_binding(Function *f, Node *n) {
  Node *name = n->items;
  int valid = name && name->kind == N_STRING && !name->next;
  uint16_t units[128];
  if (valid) {
    valid = name->text_length <= 127;
    for (size_t i = 0; valid && i < name->text_length; i++) {
      units[i] = (unsigned char)name->text[i];
    }
    valid = valid && zx_native_name(units, name->text_length);
  }
  if (!valid) {
    source_error(n->source, n->start,
                 "native requires a literal dotted name such as "
                 "\"love.graphics.rectangle\"");
  }
  return TEMP(f, NATIVE, frontend_string(f->frontend, name->text, name->text_length));
}

/* Large literal lookup tables otherwise consume a register and an unrolled
 * native assignment per element. The ZX string pool carries 16-bit units
 * directly. Construct a fresh, mutable array each time the expression runs. */
static uint32_t integer_array(Function *f, Node *items, size_t count) {
  uint16_t *units = resize(NULL, count, sizeof *units);
  size_t at = 0;
  for (Node *item = items; item; item = item->next) {
    units[at++] = (uint16_t)item->number;
  }
  uint32_t data = TEMP(f, STRING, frontend_units(f->frontend, units, count));
  free(units);
  uint32_t result = temporary(f, ZX_OP_ARRAY, NULL, 0);
  uint32_t index = number(f, 0), end = number(f, count), one = number(f, 1);
  uint32_t top = output(f)->length;
  uint32_t more = TEMP(f, ARITH, 8, index, end);
  uint32_t done = EMIT(f, BRANCH, more, 0);
  uint32_t value =
      TEMP(f, METHOD, data, frontend_name(f->frontend, "charCodeAt"), index);
  EMIT(f, SET, result, index, value);
  uint32_t next = TEMP(f, ARITH, 0, index, one);
  EMIT(f, MOVE, index, next);
  EMIT(f, JUMP, top);
  output(f)->code[done].args[1] = output(f)->length;
  return result;
}

/* The operator adapter has already applied ToNumeric exactly once. Only
 * numbers and BigInts can reach this point. Inspect the storage tag without
 * constructing a language type name or asking the operand to convert again. */
static void bigint_unit(Function *f, uint32_t value, uint32_t one) {
  uint32_t kind = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_VALUE_TYPE), value);
  uint32_t big = TEMP(f, ARITH, 7, kind, number(f, ZX_NUMBER));
  uint32_t skip = EMIT(f, BRANCH, big, 0);
  EMIT(f, MOVE, one, TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_BIGINT), one));
  output(f)->code[skip].args[1] = output(f)->length;
}

static void numeric_operand(Function *f, uint32_t value, uint32_t *unit) {
  /* JavaScript variables and properties can change numeric kind between
   * updates. Dispatch on the value just read, including for postfix. */
  uint32_t kind = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), value);
  uint32_t bigint = TEMP(f, ARITH, 6, kind, string(f, "bigint"));
  uint32_t numeric = EMIT(f, BRANCH, bigint, 0);
  if (unit) {
    uint32_t big = TEMP(f, BUILTIN, ZX_BUILTIN_BIGINT);
    EMIT(f, MOVE, *unit, TEMP(f, CALL, big, *unit));
  }
  uint32_t ready = EMIT(f, JUMP, 0);
  output(f)->code[numeric].args[1] = output(f)->length;
  uint32_t convert = TEMP(f, BUILTIN, ZX_BUILTIN_NUMBER);
  EMIT(f, MOVE, value, TEMP(f, CALL, convert, value));
  output(f)->code[ready].args[0] = output(f)->length;
}

/* Select a precompiled parameter/body pair by argument count and string
 * values, then create a fresh closure and prototype on each call. */
static uint32_t compiled_constructor(Function *f, Node *ctor) {
  Function child;
  start(&child, f->frontend, f->module, f, ctor->text, ctor->start);
  child.locals = 2;
  ZxFunction *fn = output(&child);
  fn->arity = 2;
  fn->parameters = resize(NULL, 2, 1);
  fn->parameters[0] = TYPE_UNKNOWN;
  fn->parameters[1] = ZX_ARRAY;
  uint32_t target = TEMP(&child, LOCAL_GET, 0);
  uint32_t args = TEMP(&child, LOCAL_GET, 1);
  uint32_t length = TEMP(&child, GET, args, string(&child, "length"));
  /* Every argument becomes a text first, in their order. */
  uint32_t at = number(&child, 0), one = number(&child, 1);
  uint32_t top = output(&child)->length;
  uint32_t more = EMIT(&child, BRANCH, TEMP(&child, ARITH, 8, at, length), 0);
  EMIT(&child, SET, args, at,
       TEMP(&child, CALL, TEMP(&child, BUILTIN, ZX_BUILTIN_STRING),
            TEMP(&child, GET, args, at)));
  EMIT(&child, MOVE, at, TEMP(&child, ARITH, 0, at, one));
  EMIT(&child, JUMP, top);
  output(&child)->code[more].args[1] = output(&child)->length;
  for (Node *entry = ctor->items; entry; entry = entry->next) {
    size_t count = 0;
    for (Node *arg = entry->items; arg; arg = arg->next) {
      count++;
    }
    Words skip = {0};
    uint32_t same = TEMP(&child, ARITH, 6, length, number(&child, count));
    push(&skip, EMIT(&child, BRANCH, same, 0));
    size_t index = 0;
    for (Node *arg = entry->items; arg; arg = arg->next) {
      uint32_t actual = TEMP(&child, GET, args, number(&child, index++));
      same = TEMP(&child, ARITH, 6, actual, expression(&child, arg));
      push(&skip, EMIT(&child, BRANCH, same, 0));
    }
    /* A rejected constant body throws when the constructor is called. */
    uint32_t result = entry->a->kind == N_CALL ? expression(&child, entry->a)
                                               : closure(&child, entry->a, "anonymous");
    uint32_t direct = EMIT(&child, BRANCH, target, 0);
    uint32_t proto = TEMP(&child, GET, target, string(&child, "prototype"));
    uint32_t box = TEMP(&child, BUILTIN, ZX_BUILTIN_OBJECT);
    uint32_t object = TEMP(&child, ARITH, 6, proto, TEMP(&child, CALL, box, proto));
    uint32_t primitive = EMIT(&child, BRANCH, object, 0);
    uint32_t set = TEMP(&child, BUILTIN, ZX_BUILTIN_OBJECT_SET_PROTOTYPE);
    TEMP(&child, CALL, set, result, proto);
    output(&child)->code[primitive].args[1] = output(&child)->length;
    output(&child)->code[direct].args[1] = output(&child)->length;
    EMIT(&child, RETURN, result);
    for (size_t i = 0; i < skip.count; i++) {
      output(&child)->code[skip.data[i]].args[1] = output(&child)->length;
    }
    free(skip.data);
  }
  uint32_t error = TEMP(&child, BUILTIN, ZX_BUILTIN_EVAL_ERROR);
  EMIT(&child, THROW,
       TEMP(&child, CALL, error,
            string(&child, "Function source was not known at compile time")));
  finish(&child);
  uint32_t raw = close_child(f, &child, ctor);
  uint32_t wrap = TEMP(f, BUILTIN, ZX_BUILTIN_FUNCTION_WRAP);
  uint32_t constructor =
      TEMP(f, CALL, wrap, raw, number(f, 2), number(f, 1), number(f, 1));
  uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  uint32_t proto = TEMP(f, CALL, get, string(f, ctor->text));
  uint32_t original = TEMP(f, GET, proto, string(f, "constructor"));
  if (!(ctor->flags & F_CONSTRUCT)) {
    /* These constructors inherit from Function, not Function.prototype. */
    uint32_t base = TEMP(f, CALL, get, string(f, "Function"));
    uint32_t parent = TEMP(f, GET, base, string(f, "constructor"));
    uint32_t set = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_SET_PROTOTYPE);
    TEMP(f, CALL, set, constructor, parent);
  }
  uint32_t desc = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), proto,
                       frontend_name(f->frontend, "writable"), TEMP(f, BOOLEAN, 0));
  uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE);
  TEMP(f, CALL, define, constructor, string(f, "prototype"), desc);
  return TEMP(f, ARRAY, original, constructor);
}

/* A DOM host looks up names lazily. A native command installs the same
 * selected bindings on its shared timer scope before user code runs. */
static void give_language_values(Function *f, Node *fn) {
  uint32_t lookup = expression(f, fn);
  uint32_t html = TEMP(f, NATIVE, frontend_string(f->frontend, "html.document", 13));
  uint32_t document = TEMP(f, CALL, html, TEMP(f, BOOLEAN, 0));
  uint32_t none =
      EMIT(f, BRANCH, TEMP(f, ARITH, binary_id("!=="), document, undefined(f)), 0);
  EMIT(f, SET, document, string(f, "[[language]]"), lookup);
  uint32_t done = EMIT(f, JUMP, 0);
  output(f)->code[none].args[1] = output(f)->length;
  uint32_t host = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_DOCUMENT));
  uint32_t absent =
      EMIT(f, BRANCH, TEMP(f, ARITH, binary_id("!=="), host, undefined(f)), 0);
  TEMP(f, CALL, lookup, TEMP(f, GET, host, string(f, "defaultView")));
  output(f)->code[absent].args[1] = output(f)->length;
  output(f)->code[done].args[0] = output(f)->length;
}

static void refuse_variable(Function *f, const char *name) {
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW,
       TEMP(f, CALL, error, string(f, "The global object refuses a variable"),
            string(f, name)));
}

/* The descriptor of a variable that a script adds to the global object. */
static uint32_t variable_descriptor(Function *f, const Symbol *s, uint32_t value) {
  uint32_t yes = TEMP(f, BOOLEAN, 1);
  return TEMP(f, OBJECT, frontend_name(f->frontend, "value"), value,
              frontend_name(f->frontend, "writable"), yes,
              frontend_name(f->frontend, "enumerable"), yes,
              frontend_name(f->frontend, "configurable"),
              s->permanent ? TEMP(f, BOOLEAN, 0) : yes);
}

static uint32_t own_descriptor(Function *f, uint32_t object, const char *name) {
  return TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DESCRIPTOR), object,
              string(f, name));
}

/* Before a script runs, the global object gets its variables. If it refuses one of
 * them, it gets none. */
static void declare_script(Function *f, Symbol *symbols) {
  for (int create = 0; create < 2; create++) {
    for (Symbol *s = symbols; s; s = s->next) {
      Node *holder = s->holder || create ? s->holder : s->judge;
      if (!holder || (create && s->declaration->kind == N_FUNCTION)) {
        continue; /* A function comes with its value. */
      }
      uint32_t object = expression(f, holder);
      uint32_t own = own_descriptor(f, object, s->name);
      uint32_t missing = TEMP(f, ARITH, binary_id("==="), own, undefined(f));
      uint32_t there = EMIT(f, BRANCH, missing, 0);
      if (create) {
        uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_DEFINE);
        TEMP(f, CALL, define, object, string(f, s->name),
             variable_descriptor(f, s, undefined(f)));
        output(f)->code[there].args[1] = output(f)->length;
        continue;
      }
      uint32_t open =
          TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_EXTENSIBLE), object);
      uint32_t closed = EMIT(f, BRANCH, open, 0);
      uint32_t done = EMIT(f, JUMP, 0);
      output(f)->code[closed].args[1] = output(f)->length;
      refuse_variable(f, s->name);
      output(f)->code[there].args[1] = output(f)->length;
      if (s->declaration->kind == N_FUNCTION) {
        /* A function replaces what can change or what a variable could be. */
        uint32_t fixed =
            TEMP(f, UNARY, 0, TEMP(f, GET, own, string(f, "configurable")));
        uint32_t skip = EMIT(f, BRANCH, fixed, 0);
        uint32_t writable =
            EMIT(f, BRANCH, TEMP(f, GET, own, string(f, "writable")), 0);
        uint32_t listed =
            EMIT(f, BRANCH, TEMP(f, GET, own, string(f, "enumerable")), 0);
        uint32_t fine = EMIT(f, JUMP, 0);
        output(f)->code[writable].args[1] = output(f)->code[listed].args[1] =
            output(f)->length;
        refuse_variable(f, s->name);
        output(f)->code[skip].args[1] = output(f)->code[fine].args[0] =
            output(f)->length;
      }
      output(f)->code[done].args[0] = output(f)->length;
    }
  }
}

/* Gives the global object the function S of a script. */
static void declare_script_function(Function *f, Symbol *s, uint32_t value) {
  uint32_t object = expression(f, s->holder), name = string(f, s->name);
  uint32_t own = own_descriptor(f, object, s->name);
  uint32_t desc = TEMP(f, OBJECT, frontend_name(f->frontend, "value"), value);
  uint32_t there =
      EMIT(f, BRANCH, TEMP(f, ARITH, binary_id("!=="), own, undefined(f)), 0);
  uint32_t fixed = TEMP(f, UNARY, 0, TEMP(f, GET, own, string(f, "configurable")));
  uint32_t open = EMIT(f, BRANCH, fixed, 0);
  uint32_t done = EMIT(f, JUMP, 0);
  output(f)->code[there].args[1] = output(f)->code[open].args[1] = output(f)->length;
  EMIT(f, MOVE, desc, variable_descriptor(f, s, value));
  output(f)->code[done].args[0] = output(f)->length;
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_DEFINE), object, name, desc);
  TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_PROPERTY_SET), object, name, value, object);
}

static uint32_t realm_start(Function *, Node *, Symbol *);
static uint32_t realm_factory(Function *, Node *);

/* A standalone image has no host evaluator. An indirect eval value calls
 * the compiled script for its source argument, in the global environment.
 * Evaluating the callee normally preserves ordinary property replacement. */
static void eval_parameters_of(Function *child, int isolated) {
  child->locals = isolated ? 2 : 1;
  ZxFunction *fn = output(child);
  fn->arity = child->locals;
  fn->parameters = resize(NULL, fn->arity, 1);
  memset(fn->parameters, TYPE_UNKNOWN, fn->arity);
}

/* Runs the script of BODY and returns if SOURCE is its text. */
static void eval_script_of(Function *child, Node *body, uint32_t source, int isolated) {
  uint32_t literal = TEMP(
      child, STRING, frontend_string(child->frontend, body->text, body->text_length));
  uint32_t match = TEMP(child, ARITH, binary_id("==="), source, literal);
  uint32_t next = EMIT(child, BRANCH, match, 0);
  for (Symbol *s = body->a->scope->symbols; s; s = s->next) {
    if (s->lexical_ready) {
      EMIT(child, GLOBAL_SET, s->module->index, s->lexical_ready,
           TEMP(child, BOOLEAN, 1));
    }
  }
  declare_script(child, body->a->scope->symbols);
  uint32_t result;
  if (isolated) {
    uint32_t thunk = expression(child, body->a);
    result = TEMP(child, CALL, thunk, TEMP(child, LOCAL_GET, 1));
  } else {
    result = expression(child, body);
  }
  EMIT(child, RETURN, result);
  output(child)->code[next].args[1] = output(child)->length;
}

/* No script has the text SOURCE. Other values are their own result. */
static void eval_rest(Function *child, uint32_t source) {
  uint32_t kind = TEMP(child, CALL, TEMP(child, BUILTIN, ZX_BUILTIN_TYPE_NAME), source);
  uint32_t is_text =
      TEMP(child, ARITH, binary_id("==="), kind, string(child, "string"));
  uint32_t other = EMIT(child, BRANCH, is_text, 0);
  uint32_t error = TEMP(child, BUILTIN, ZX_BUILTIN_EVAL_ERROR);
  EMIT(child, THROW,
       TEMP(child, CALL, error,
            string(child, "Script source was not known at compile time")));
  output(child)->code[other].args[1] = output(child)->length;
  EMIT(child, RETURN, source);
  finish(child);
}

static uint32_t indirect_eval(Function *f, Node *n, int isolated) {
  Function child;
  start(&child, f->frontend, f->module, f, "<lambda>eval", n->start);
  child.isolated = 1;
  eval_parameters_of(&child, isolated);
  uint32_t source = TEMP(&child, LOCAL_GET, 0);
  for (Node *body = n->items; body; body = body->next) {
    if (body->text != frontend_realm_names) {
      eval_script_of(&child, body, source, isolated);
    }
  }
  eval_rest(&child, source);
  return close_child(f, &child, n);
}

/* The value of the name eval: one function for the whole module, which knows the
 * scripts of every place that names it. A realm of its own has its own function. */
static uint32_t script_value(Function *f, Node *n, struct ScriptValue *known) {
  for (Function *outer = f; outer; outer = outer->parent) {
    if (outer->isolated || outer->realm) {
      return indirect_eval(f, n, 0);
    }
  }
  SourceModule *m = f->module;
  ZxModule *image = &f->frontend->runtime->program.modules[m->index];
  if (!known->uses) {
    known->function = reserve_function(f->frontend);
    known->slot = image->slots++;
  }
  struct ScriptUse *use = source_alloc(&f->frontend->arena, sizeof *use);
  *use = (struct ScriptUse){n, known->uses};
  known->uses = use;
  uint32_t value = TEMP(f, GLOBAL_GET, m->index, known->slot);
  uint32_t absent = TEMP(f, ARITH, binary_id("==="), value, undefined(f));
  uint32_t made = EMIT(f, BRANCH, absent, 0);
  EMIT(f, MOVE, value, TEMP(f, CLOSURE, known->function));
  EMIT(f, GLOBAL_SET, m->index, known->slot, value);
  output(f)->code[made].args[1] = output(f)->length;
  return value;
}

/* Two places can name the same text. */
static int repeated_script(const struct ScriptUse *use, const Node *body) {
  for (const struct ScriptUse *earlier = use->next; earlier; earlier = earlier->next) {
    for (const Node *b = earlier->name->items; b; b = b->next) {
      if (b->text_length == body->text_length &&
          !memcmp(b->text, body->text, body->text_length)) {
        return 1;
      }
    }
  }
  return 0;
}

static void lower_scripts(Frontend *frontend, SourceModule *module,
                          struct ScriptValue *known, const char *name) {
  Function f;
  start_reserved(&f, frontend, module, NULL, name, known->uses->name->start,
                 known->function);
  eval_parameters_of(&f, 0);
  uint32_t source = TEMP(&f, LOCAL_GET, 0);
  /* A script can name eval itself, which adds a use in front of the others. */
  for (struct ScriptUse *done = NULL; done != known->uses;) {
    struct ScriptUse *first = known->uses;
    for (struct ScriptUse *use = first; use != done; use = use->next) {
      for (Node *body = use->name->items; body; body = body->next) {
        if (body->text != frontend_realm_names && !repeated_script(use, body)) {
          eval_script_of(&f, body, source, 0);
        }
      }
    }
    done = first;
  }
  eval_rest(&f, source);
}

void frontend_lower_eval(Frontend *frontend, SourceModule *module) {
  /* Scripts first, as they can name eval. An eval can name runScript in return. */
  while (module->scripts.uses || module->evals.uses) {
    struct ScriptValue *known =
        module->scripts.uses ? &module->scripts : &module->evals;
    lower_scripts(frontend, module, known,
                  known == &module->scripts ? "<lambda>runScript" : "<lambda>eval");
    known->uses = NULL;
  }
}

/* Functions of C modules, which both languages read from their constructor. */
static int promise_static(int id) {
  return (id >= FRONTEND_PROMISE_RESOLVE && id <= FRONTEND_ARRAY_FROM_ASYNC) ||
         id == FRONTEND_ITERATOR_FROM || id == FRONTEND_MAP_GROUP_BY;
}

/* The constructor is a C module's, not the engine's. */
static int module_constructor(int id) {
  return id == FRONTEND_PROMISE || id == FRONTEND_DISPOSABLE_STACK ||
         id == FRONTEND_ASYNC_DISPOSABLE_STACK;
}

/* A static method of Object that the program may replace: then it is read at
 * run time. */
/* Marks in NEEDED the C modules after the one at AFTER that LIBRARY needs started. */
static void mark_needed(const SourceModule *library, int after, unsigned char *needed) {
  if (!library || !library->c99 || library->index <= after || needed[library->index]) {
    return;
  }
  needed[library->index] = 1;
  for (const ModuleImport *edge = library->c99_imports; edge; edge = edge->next) {
    mark_needed(edge->target, after, needed);
  }
  mark_needed(library->javascript_json, after, needed);
  mark_needed(library->javascript_regexp, after, needed);
}

/* A library linked after the operand kinds, so after every module of the program: start
 * it and the modules it brought now, in their order. A module after this one may have
 * brought the library before; then only the library is missing. C initializers are
 * guarded. */
static void start_late_library(Function *f, SourceModule *module, SourceModule *library,
                               int started) {
  if (started || library->index < module->index) {
    return;
  }
  Frontend *frontend = f->frontend;
  int first = frontend->late_modules > module->index ? frontend->late_modules
                                                     : module->index + 1;
  if (library->index < first) {
    first = library->index;
  }
  /* They can use modules from before the operand kinds that have not started yet. */
  unsigned char *needed =
      source_alloc(&frontend->arena, frontend->runtime->program.module_count);
  for (SourceModule *later = frontend->modules; later; later = later->next) {
    if (later->index >= first && later->index <= library->index) {
      mark_needed(later, module->index, needed);
    }
  }
  for (int index = module->index + 1; index <= library->index; index++) {
    for (SourceModule *later = frontend->modules; needed[index] && later;
         later = later->next) {
      if (later->index == index) {
        TEMP(f, CALL, TEMP(f, CLOSURE, frontend->runtime->program.modules[index].init));
      }
    }
  }
}

/* The function Symbol or BigInt itself, which comes with what its values share. */
static uint32_t value_constructor(Function *f, int id) {
  uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  uint32_t parent =
      TEMP(f, CALL, get, string(f, id == ZX_BUILTIN_SYMBOL ? "Symbol" : "BigInt"));
  return TEMP(f, GET, parent, string(f, "constructor"));
}

/* Whether the operands of this call need no conversion, so that the runner's own
 * operation ID can take them. */
static int unconverted_operands(Function *f, Node *n, int id) {
  Node *first = n->items;
  switch (id) {
  case ZX_BUILTIN_SYMBOL:
    return !first || (!first->next && expression_kinds(f->module, first) == K_STRING);
  case ZX_BUILTIN_SYMBOL_FOR:
    return first && !first->next && expression_kinds(f->module, first) == K_STRING;
  case ZX_BUILTIN_BIGINT:
    return first && !first->next &&
           !(expression_kinds(f->module, first) &
             ~(K_NUMBER | K_STRING | K_BOOL | K_BIGINT));
  case ZX_BUILTIN_BIGINT_AS_INT_N:
  case ZX_BUILTIN_BIGINT_AS_UINT_N:
    return first && first->next && !first->next->next && first->kind == N_NUMBER &&
           first->number == (uint32_t)first->number &&
           expression_kinds(f->module, first->next) == K_BIGINT;
  default:
    return 0;
  }
}

static int enumeration_method(int id) {
  return id == ZX_BUILTIN_OBJECT_KEYS || id == ZX_BUILTIN_OBJECT_VALUES ||
         id == ZX_BUILTIN_OBJECT_ENTRIES;
}

static int replaceable_static_method(Function *f, Node *member, int id) {
  if (member->kind != N_GET || !f->module->escapes_object_statics) {
    return 0;
  }
  return (frontend_javascript(f->module) ||
          (f->lua_library && enumeration_method(id))) &&
         id >= 0 && id != ZX_BUILTIN_PROTOTYPE &&
         frontend_builtin(member->a) == ZX_BUILTIN_OBJECT;
}

static uint32_t date_export(Function *f, const char *name) {
  return library_export(f, f->module->javascript_date, name);
}

static uint32_t date_constructor(Function *f) {
  return TEMP(f, CALL, date_export(f, "getDate"));
}

static uint32_t regexp_export(Function *f, const char *name) {
  return library_export(f, f->module->javascript_regexp, name);
}

static uint32_t number_list(Function *f, const uint32_t *values, size_t count) {
  if (!count) {
    return undefined(f);
  }
  uint32_t *items = malloc((count + 1) * sizeof *items);
  if (!items) {
    zx_error("out of memory");
  }
  items[0] = number(f, 0);
  for (size_t i = 1; i <= count; i++) {
    items[i] = number(f, values[i]);
  }
  uint32_t list = temporary(f, ZX_OP_ARRAY, items, count + 1);
  free(items);
  return list;
}

/* The module slot that holds the state of the literal N. */
static uint32_t regexp_slot(Function *f, Node *n) {
  if (!n->direct_ready) {
    n->target.function_index =
        f->frontend->runtime->program.modules[f->module->index].slots++;
    n->direct_ready = 1;
  }
  return n->target.function_index;
}

/* The hidden state of the RegExp objects that a literal makes: [pattern, shape,
 * source, extras] as in ziran/javascript/regexp. It is made once. An invalid
 * literal throws when it runs. */
static uint32_t regexp_state(Function *f, Node *n, double *given) {
  Frontend *frontend = f->frontend;
  uint32_t source = frontend_string(frontend, n->text, n->text_length);
  uint32_t flags = frontend_string(frontend, n->a->text, n->a->text_length);
  ZxHeap *text = frontend->runtime->program.strings[source].heap;
  ZxHeap *letters = frontend->runtime->program.strings[flags].heap;
  RegExpLiteral literal;
  regexp_translate(text->text, text->length, letters->text, letters->length, &literal);
  if (*literal.error) {
    uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_SYNTAX_ERROR);
    EMIT(f, THROW, TEMP(f, CALL, error, string(f, literal.error)));
    *given = 0;
    return undefined(f);
  }
  *given = literal.shape;
  if (literal.uncertain) {
    source_warning(n->source, n->start,
                   "this pattern repeats a group that prefers to match nothing. It can "
                   "end earlier here than in other JavaScript engines");
  }
  uint32_t module = f->module->index;
  uint32_t slot = regexp_slot(f, n);
  uint32_t cached = TEMP(f, GLOBAL_GET, module, slot);
  uint32_t missing = TEMP(f, ARITH, 6, cached, undefined(f));
  uint32_t skip = EMIT(f, BRANCH, missing, 0);
  uint32_t compile = TEMP(f, BUILTIN, ZX_BUILTIN_PATTERN_COMPILE);
  uint32_t pattern =
      TEMP(f, STRING, frontend_units(frontend, literal.pattern, literal.length));
  uint32_t values[4] = {TEMP(f, CALL, compile, pattern, number(f, literal.options)),
                        number(f, literal.shape), TEMP(f, STRING, source)};
  if (literal.group_count || literal.parent_count || literal.name_count) {
    uint32_t groups = number_list(f, literal.groups, literal.group_count);
    uint32_t parents = number_list(f, literal.parents, literal.parent_count);
    uint32_t names = undefined(f);
    if (literal.name_count) {
      frontend->regexp_parts |= REGEXP_GROUPS;
      uint32_t *pairs = malloc(literal.name_count * sizeof *pairs);
      if (!pairs) {
        zx_error("out of memory");
      }
      for (size_t i = 0; i < literal.name_count; i++) {
        RegExpName name = literal.name[i];
        uint32_t units =
            frontend_units(frontend, literal.names + name.start, name.length);
        pairs[i] = TEMP(f, ARRAY, TEMP(f, STRING, units), number(f, name.group));
      }
      names = temporary(f, ZX_OP_ARRAY, pairs, literal.name_count);
      free(pairs);
    }
    values[3] = TEMP(f, ARRAY, groups, parents, names,
                     number(f, (double)literal.engine_groups));
  } else {
    /* A missing item would be looked up in Array.prototype. */
    values[3] = undefined(f);
  }
  regexp_free(&literal);
  uint32_t state = temporary(f, ZX_OP_ARRAY, values, 4);
  EMIT(f, GLOBAL_SET, module, slot, state);
  EMIT(f, MOVE, cached, state);
  output(f)->code[skip].args[1] = output(f)->length;
  return cached;
}

/* Translates the literal N without making code. Returns its shape, or -1 when it
 * is invalid. PLAIN says that its groups are the engine's, without names. */
static double regexp_form(Function *f, Node *n, int *plain) {
  Frontend *frontend = f->frontend;
  uint32_t source = frontend_string(frontend, n->text, n->text_length);
  uint32_t flags = frontend_string(frontend, n->a->text, n->a->text_length);
  ZxHeap *text = frontend->runtime->program.strings[source].heap;
  ZxHeap *letters = frontend->runtime->program.strings[flags].heap;
  RegExpLiteral literal;
  regexp_translate(text->text, text->length, letters->text, letters->length, &literal);
  if (*literal.error) {
    return -1;
  }
  *plain = !literal.group_count && !literal.parent_count && !literal.name_count;
  regexp_free(&literal);
  return literal.shape;
}

/* The SDK's own modules never replace a method of RegExp objects. Nor does a module
 * that only has types, which gets no number. */
static int sdk_module(Function *f, const SourceModule *module) {
  if (module->index < 0) {
    return 1;
  }
  static const char scheme[] = "package://ziran/";
  const ZxProgram *p = &f->frontend->runtime->program;
  const ZxHeap *id = p->strings[p->modules[module->index].id].heap;
  size_t i = 0;
  while (i < sizeof scheme - 1 && i < id->length &&
         id->text[i] == (uint16_t)scheme[i]) {
    i++;
  }
  return i == sizeof scheme - 1;
}

/* N as one string, when it is that or a sum of strings. */
static Node *constant_text(Function *f, Node *n) {
  if (n->kind != N_BINARY || strcmp(n->text, "+")) {
    return n->kind == N_STRING ? n : NULL;
  }
  Node *left = constant_text(f, n->a), *right = left ? constant_text(f, n->b) : NULL;
  if (!right) {
    return NULL;
  }
  char *text = source_alloc(&f->frontend->arena,
                            left->text_length + right->text_length + (size_t)1);
  memcpy(text, left->text, left->text_length);
  memcpy(text + left->text_length, right->text, right->text_length);
  Node *sum = source_node(n->source, N_STRING, n->start);
  sum->text = text;
  sum->text_length = left->text_length + right->text_length;
  sum->scope = n->scope;
  return sum;
}

/* Turns new RegExp("text", "flags") into the literal of the same pattern, which
 * needs no translator in the program. An invalid one stays and throws. */
static void regexp_constant(Function *f, Node *n) {
  if (n->kind != N_CALL || !(n->flags & F_CONSTRUCT) || !n->items ||
      frontend_builtin(n->a) != FRONTEND_REGEXP) {
    return;
  }
  Node *pattern = constant_text(f, n->items), *flags = n->items->next;
  if (!pattern || !pattern->text_length ||
      (flags && (flags->kind != N_STRING || flags->next))) {
    return;
  }
  Frontend *frontend = f->frontend;
  uint32_t source = frontend_string(frontend, pattern->text, pattern->text_length);
  uint32_t letters = flags ? frontend_string(frontend, flags->text, flags->text_length)
                           : frontend_string(frontend, "", 0);
  ZxHeap *text = frontend->runtime->program.strings[source].heap;
  ZxHeap *modes = frontend->runtime->program.strings[letters].heap;
  for (size_t i = 0; i < text->length; i++) {
    /* The source of the object would show these escaped. */
    if (text->text[i] == '/' || text->text[i] == '\n' || text->text[i] == '\r' ||
        text->text[i] == 0x2028 || text->text[i] == 0x2029) {
      return;
    }
  }
  RegExpLiteral literal;
  regexp_translate(text->text, text->length, modes->text, modes->length, &literal);
  if (*literal.error) {
    return;
  }
  regexp_free(&literal);
  if (!flags) {
    flags = source_node(n->source, N_STRING, n->start);
    flags->text = "";
    flags->scope = n->scope;
  }
  n->kind = N_REGEXP;
  n->flags &= ~F_CONSTRUCT;
  n->text = pattern->text;
  n->text_length = pattern->text_length;
  n->a = flags;
  n->items = NULL;
  n->direct_ready = 0;
}

/* The literal that N is, or that a constant of this module holds. */
static Node *regexp_value(Function *f, Node *n) {
  n = frontend_reference(n);
  if (n->kind == N_NAME && n->symbol) {
    Symbol *symbol = frontend_resolve(n->symbol);
    Node *declared = symbol ? symbol->declaration : NULL;
    if (!declared || (symbol->module && symbol->module != f->module) ||
        symbol->written || declared->kind != N_BIND || !(declared->flags & F_CONST) ||
        !declared->b || (declared->a && declared->a->kind != N_NAME)) {
      return NULL;
    }
    n = frontend_reference(declared->b);
  }
  regexp_constant(f, n);
  return n->kind == N_REGEXP ? n : NULL;
}

/* PREFIX and then the text of VALUE, the value of N, as ToString gives it. */
static uint32_t template_text(Function *f, Node *n, uint32_t prefix, uint32_t value) {
  note_conversion(f, n);
  if (!plain_type(frontend_infer(f->frontend, n->scope, n))) {
    value = property_key(f, value); /* A symbol stays one and is refused. */
  }
  return TEMP(f, METHOD, prefix, frontend_name(f->frontend, "concat"), value);
}

/* Adds the parts of the template N to the operands of one concat. A value that can be
 * a symbol ends that operation, so that its error comes before the next substitution
 * is evaluated. */
static void template_parts(Function *f, Node *n, Words *args) {
  if (n->kind != N_BINARY || !(n->flags & F_TEMPLATE)) {
    push(args, expression(f, n));
    push(args, frontend_name(f->frontend, "concat"));
    return;
  }
  template_parts(f, n->a, args);
  if (n->b->kind == N_STRING && !n->b->text_length) {
    return;
  }
  note_conversion(f, n->b);
  uint32_t value = expression(f, n->b);
  int plain = plain_type(frontend_infer(f->frontend, n->b->scope, n->b));
  push(args, plain ? value : property_key(f, value));
  if (!plain) {
    args->data[0] = temporary(f, ZX_OP_METHOD, args->data, args->count);
    args->count = 2;
  }
}

/* Whether no module can replace what the class does, nor, for a pattern that
 * REMEMBERS its last match, where that ended. */
static int regexp_untouched(Function *f, int remembers) {
  for (SourceModule *module = f->frontend->modules; module; module = module->next) {
    if (!sdk_module(f, module) &&
        (module->changes_regexp || module->reflects_prototypes ||
         (remembers && module->changes_last_index))) {
      return 0;
    }
  }
  return 1;
}

/* What the program can see of a match object besides its texts. */
enum {
  MATCH_LENGTH = 1,
  MATCH_INDEX = 2,
  MATCH_INPUT = 4,
  MATCH_GROUPS = 8,
  MATCH_ANY = 15
};

/* What N reads of the match object MATCH, which has COUNT texts. */
static unsigned match_reads(Node *n, Symbol *match, double count) {
  if (!n) {
    return 0;
  }
  Node *object = n->kind == N_GET || n->kind == N_INDEX ? frontend_reference(n->a) : n;
  if (object != n && object->symbol && frontend_resolve(object->symbol) == match) {
    if (n->kind == N_INDEX) {
      Node *key = frontend_reference(n->b);
      double at = key->kind == N_NUMBER ? key->number : -1;
      return at >= 0 && at < count && at == floor(at) ? 0 : MATCH_ANY;
    }
    return !strcmp(n->text, "index")    ? MATCH_INDEX
           : !strcmp(n->text, "input")  ? MATCH_INPUT
           : !strcmp(n->text, "groups") ? MATCH_GROUPS
                                        : MATCH_ANY;
  }
  if (n->symbol && frontend_resolve(n->symbol) == match) {
    return MATCH_ANY;
  }
  unsigned reads = 0;
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    reads |= match_reads(child, match, count);
  }
  reads |= match_reads(n->b, match, count) | match_reads(n->c, match, count) |
           match_reads(n->d, match, count);
  for (Node *item = n->items; item; item = item->next) {
    reads |= match_reads(item, match, count);
  }
  return reads;
}

/* Makes the match object from FOUND, the texts of a match and then its start, with
 * the properties that READS asks for. Returns the start. */
static uint32_t complete_match(Function *f, uint32_t found, double shape, uint32_t text,
                               unsigned reads) {
  uint32_t last = number(f, regexp_groups(shape) + 1.0);
  uint32_t index = TEMP(f, GET, found, last);
  if (reads & MATCH_LENGTH) {
    EMIT(f, SET, found, string(f, "length"), last);
  }
  if (reads & MATCH_INDEX) {
    EMIT(f, SET, found, string(f, "index"), index);
  }
  if (reads & MATCH_INPUT) {
    EMIT(f, SET, found, string(f, "input"), text);
  }
  if (reads & MATCH_GROUPS) {
    EMIT(f, SET, found, string(f, "groups"), undefined(f));
  }
  return index;
}

/* All matches of text.matchAll(literal), the iterable CALL of a loop, for
 * complete_match: 0 where the class must do it. */
static uint32_t matched_rows(Function *f, Node *call, double *shape, uint32_t *text) {
  if (!f->module->javascript_regexp || call->kind != N_CALL ||
      (call->flags & (F_CONSTRUCT | F_OPTIONAL)) || call->a->kind != N_GET ||
      (call->a->flags & F_OPTIONAL) || call->a->c ||
      strcmp(call->a->text, "matchAll") || !call->items || call->items->next ||
      (call->items->flags & F_SPREAD)) {
    return 0;
  }
  Node *literal = regexp_value(f, call->items), *subject = call->a->a;
  /* A constant keeps where its last match ended, and matchAll starts there. */
  if (!literal || literal != frontend_reference(call->items) ||
      !strchr(literal->a->text, 'g') || strpbrk(literal->a->text, "dy")) {
    return 0;
  }
  Type *type = frontend_infer(f->frontend, subject->scope, subject);
  int plain = 0;
  if (!type || frontend_kind(type) != ZX_STRING || !regexp_untouched(f, 0)) {
    return 0;
  }
  *shape = regexp_form(f, literal, &plain);
  if (*shape < 0 || !plain) {
    return 0;
  }
  *text = expression(f, subject);
  uint32_t state = regexp_state(f, literal, shape);
  uint32_t pattern = TEMP(f, GET, state, number(f, 0));
  uint32_t match = TEMP(f, BUILTIN, ZX_BUILTIN_PATTERN_MATCH);
  uint32_t options = number(f, 4 + 8 + (regexp_from_start(*shape) ? 2 : 0));
  return TEMP(f, CALL, match, pattern, *text, number(f, 0), options);
}

/* What only the engine's search answers, without an object of the class. */
typedef enum { SEARCH_NONE, SEARCH_TEST, SEARCH_EXEC, SEARCH_INDEX } PatternSearch;

/* literal.test(text), literal.exec(text), text.match(literal) and
 * text.search(literal), where no code can replace a method of the class and no
 * flag makes the object remember its last match. */
static int regexp_search(Function *f, Node *call, uint32_t *result) {
  if (!f->module->javascript_regexp || (call->flags & (F_CONSTRUCT | F_OPTIONAL)) ||
      call->a->kind != N_GET || (call->a->flags & F_OPTIONAL) || call->a->c ||
      !call->items || call->items->next || (call->items->flags & F_SPREAD)) {
    return 0;
  }
  const char *name = call->a->text;
  PatternSearch search = !strcmp(name, "test")                             ? SEARCH_TEST
                         : !strcmp(name, "exec") || !strcmp(name, "match") ? SEARCH_EXEC
                         : !strcmp(name, "search") ? SEARCH_INDEX
                                                   : SEARCH_NONE;
  int of_text = !strcmp(name, "match") || !strcmp(name, "search");
  Node *holder = of_text ? call->items : call->a->a;
  Node *subject = of_text ? call->a->a : call->items;
  Node *literal = search ? regexp_value(f, holder) : NULL;
  if (!literal || (search == SEARCH_EXEC && strchr(literal->a->text, 'd'))) {
    return 0;
  }
  const char *flags = literal->a->text;
  int sticky = strchr(flags, 'y') != NULL,
      named = frontend_reference(holder)->kind == N_NAME;
  /* A new object starts at 0 and nothing sees where it ends. */
  int remembers = named && search != SEARCH_INDEX && (sticky || strchr(flags, 'g'));
  if ((remembers && (of_text || strchr(flags, 'u') || strchr(flags, 'v'))) ||
      (of_text && search == SEARCH_EXEC && strchr(flags, 'g'))) {
    return 0;
  }
  Type *type = frontend_infer(f->frontend, subject->scope, subject);
  int textual = type && frontend_kind(type) == ZX_STRING;
  if (of_text && !textual) {
    return 0;
  }
  if (!regexp_untouched(f, remembers)) {
    return 0;
  }
  int plain = 0;
  double shape = regexp_form(f, literal, &plain);
  if (shape < 0 || (search == SEARCH_EXEC && !plain)) {
    return 0;
  }
  uint32_t text = of_text ? expression(f, subject) : 0, object = 0, state;
  if (named) {
    /* Its declaration has made the state. */
    object = expression(f, holder);
    state = TEMP(f, GLOBAL_GET, f->module->index, regexp_slot(f, literal));
  } else {
    state = regexp_state(f, literal, &shape);
  }
  if (!of_text) {
    text = expression(f, subject);
    if (!textual) {
      text = template_text(f, subject, string(f, ""), text);
    }
  }
  uint32_t pattern = TEMP(f, GET, state, number(f, 0));
  uint32_t match = TEMP(f, BUILTIN, ZX_BUILTIN_PATTERN_MATCH);
  int form = search == SEARCH_EXEC ? 4 : search == SEARCH_TEST && !remembers ? 16 : 0;
  uint32_t options = number(f, form + (regexp_from_start(shape) ? 2 : 0) + sticky);
  uint32_t start =
      remembers ? TEMP(f, GET, object, string(f, "lastIndex")) : number(f, 0);
  uint32_t found = TEMP(f, CALL, match, pattern, text, start, options);
  *result = found;
  if (search == SEARCH_TEST) {
    if (remembers) {
      uint32_t end = number(f, 0);
      *result = TEMP(f, ARITH, 7, found, temporary(f, ZX_OP_NULL, NULL, 0));
      uint32_t missed = EMIT(f, BRANCH, *result, 0);
      EMIT(f, MOVE, end, TEMP(f, GET, found, number(f, 1)));
      output(f)->code[missed].args[1] = output(f)->length;
      EMIT(f, SET, object, string(f, "lastIndex"), end);
    }
    return 1;
  }
  uint32_t end = remembers ? number(f, 0) : 0;
  uint32_t skip =
      EMIT(f, BRANCH, TEMP(f, ARITH, 7, found, temporary(f, ZX_OP_NULL, NULL, 0)), 0);
  if (search == SEARCH_INDEX) {
    EMIT(f, MOVE, found, TEMP(f, GET, found, number(f, 0)));
    uint32_t end = EMIT(f, JUMP, 0);
    output(f)->code[skip].args[1] = output(f)->length;
    EMIT(f, MOVE, found, number(f, -1));
    output(f)->code[end].args[0] = output(f)->length;
    return 1;
  }
  uint32_t index = complete_match(f, found, shape, text, MATCH_ANY);
  if (remembers) {
    uint32_t matched = TEMP(f, GET, found, number(f, 0));
    uint32_t size = TEMP(f, GET, matched, string(f, "length"));
    EMIT(f, MOVE, end, TEMP(f, ARITH, 0, index, size));
  }
  output(f)->code[skip].args[1] = output(f)->length;
  if (remembers) {
    EMIT(f, SET, object, string(f, "lastIndex"), end);
  }
  return 1;
}

static uint32_t expression_at(Function *f, Node *n) {
  if (!n || !n->member_name) {
    return expression_value(f, n);
  }
  if (n->member_name->text) {
    return named_value(f, n, NULL);
  }
  /* A computed key: naming its functions must not evaluate it again. */
  return n->member_name->value = expression_value(f, n);
}

static void reject_missing_request(Function *f, SourceModule *module) {
  const char *text = module->link_error;
  uint32_t error =
      TEMP(f, BUILTIN, text ? ZX_BUILTIN_SYNTAX_ERROR : ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW,
       TEMP(f, CALL, error, string(f, text ? text : module->missing_request->text)));
}

/* Back edges only need the in-progress guard. An importer outside the
 * component must wait for the job that started evaluating the cycle. */
static uint32_t evaluate_module(Function *f, SourceModule *target, int internal) {
  SourceModule *cycle = target->cycle;
  uint32_t evaluate = TEMP(f, GLOBAL_GET, target->index, target->evaluator);
  if (internal || !cycle || !cycle->cycle_task) {
    return TEMP(f, CALL, evaluate);
  }
  uint32_t task = TEMP(f, GLOBAL_GET, cycle->index, cycle->cycle_task - 1);
  uint32_t first = EMIT(f, BRANCH, task, 0);
  uint32_t ready = EMIT(f, JUMP, 0);
  output(f)->code[first].args[1] = output(f)->length;
  EMIT(f, MOVE, task, TEMP(f, CALL, evaluate));
  output(f)->code[ready].args[0] = output(f)->length;
  return task;
}

/* Check the whole dependency graph before starting any of it. A back edge
 * through an ordinary import is legal, but a namespace read into a running
 * module must throw even when the requested export does not exist. */
static void check_evaluating(Function *f, SourceModule *module, unsigned char *seen) {
  if (!module->evaluating_slot || seen[module->index]) {
    return;
  }
  seen[module->index] = 1;
  uint32_t running = TEMP(f, GLOBAL_GET, module->index, module->evaluating_slot - 1);
  uint32_t ready = EMIT(f, BRANCH, running, 0);
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW, TEMP(f, CALL, error, string(f, "module is still evaluating")));
  output(f)->code[ready].args[1] = output(f)->length;
  for (ModuleImport *edge = module->imports; edge; edge = edge->next) {
    check_evaluating(f, edge->target, seen);
  }
}

static uint32_t deferred_evaluator(Function *f, SourceModule *target) {
  Function child;
  start(&child, f->frontend, f->module, NULL, "<evaluate deferred module>", 0);
  size_t count = f->frontend->runtime->program.module_count;
  unsigned char *seen = resize(NULL, count, 1);
  memset(seen, 0, count);
  check_evaluating(&child, target, seen);
  free(seen);
  if (target->sync_evaluation && (target->deferred || target->script)) {
    uint32_t evaluate = TEMP(&child, GLOBAL_GET, target->index, target->evaluator);
    TEMP(&child, CALL, evaluate);
  }
  finish(&child);
  return TEMP(f, CLOSURE, child.index);
}

/* Capture live module slots rather than reading them during linking. The
 * adapter gets pairs in namespace key order. A deferred module has no then key. */
static uint32_t module_object(Function *f, Node *n, SourceModule *target, int defer) {
  Words pairs = {0};
  for (Symbol *s = target->scope->symbols; s; s = s->next) {
    if (s->is_type || (target->tree && !(s->declaration->flags & F_EXPORT)) ||
        (defer && !strcmp(s->name, "then"))) {
      continue;
    }
    Function child;
    start(&child, f->frontend, f->module, NULL, "<module binding>", 0);
    uint32_t value = read_symbol(&child, s, n);
    EMIT(&child, RETURN, value);
    finish(&child);
    uint32_t name = frontend_name(f->frontend, s->name);
    ZxValue *strings = f->frontend->runtime->program.strings;
    size_t i = pairs.count;
    push(&pairs, name);
    push(&pairs, child.index);
    while (i && namespace_before(strings[name].heap, strings[pairs.data[i - 2]].heap)) {
      pairs.data[i] = pairs.data[i - 2];
      pairs.data[i + 1] = pairs.data[i - 1];
      i -= 2;
    }
    pairs.data[i] = name;
    pairs.data[i + 1] = child.index;
  }
  for (size_t i = 0; i < pairs.count; i += 2) {
    pairs.data[i] = TEMP(f, STRING, pairs.data[i]);
    pairs.data[i + 1] = TEMP(f, CLOSURE, pairs.data[i + 1]);
  }
  uint32_t readers = temporary(f, ZX_OP_ARRAY, pairs.data, pairs.count);
  free(pairs.data);
  if (!defer) {
    return TEMP(f, CALL,
                library_export(f, f->module->javascript_proxy, "moduleNamespace"),
                readers);
  }
  uint32_t evaluate = deferred_evaluator(f, target);
  uint32_t create = library_export(f, f->module->javascript_proxy, "deferredNamespace");
  return TEMP(f, CALL, create, evaluate, readers);
}

/* A module has one object of each kind, which its first use makes. */
static uint32_t cached_object(Function *f, Node *n, SourceModule *target, int defer) {
  uint32_t slot = defer ? target->defer_slot : target->namespace_slot;
  uint32_t cached = TEMP(f, GLOBAL_GET, target->index, slot);
  uint32_t missing = TEMP(f, ARITH, 6, cached, undefined(f));
  uint32_t skip = EMIT(f, BRANCH, missing, 0);
  uint32_t value = module_object(f, n, target, defer);
  EMIT(f, GLOBAL_SET, target->index, slot, value);
  EMIT(f, MOVE, cached, value);
  output(f)->code[skip].args[1] = output(f)->length;
  return cached;
}

/* A standalone module has an image-relative identity. Its URL must not leak the
 * build directory. Use the emitted module extension and escape path delimiters. */
static void module_metadata(Function *f, Node *name, uint32_t meta) {
  const char *source = frontend_module_file(f->frontend, f->module);
  const char *file = frontend_script_output(&f->frontend->arena, source);
  const char *base = strstr(file, "://") ? "" : "file:///";
  char *url = source_alloc(&f->frontend->arena, strlen(base) + 3 * strlen(file) + 1);
  strcpy(url, base);
  char *out = url + strlen(base);
  static const char hex[] = "0123456789ABCDEF";
  for (const unsigned char *at = (unsigned char *)file; *at; at++) {
    if (*at <= ' ' || *at >= 127 || strchr("#%?", *at)) {
      *out++ = '%';
      *out++ = hex[*at >> 4];
      *out++ = hex[*at & 15];
    } else {
      *out++ = *at;
    }
  }
  *out = 0;
  EMIT(f, SET, meta, string(f, "url"), string(f, url));

  /* Resolve against the original module URL, even when user code changes
   * meta.url or stores resolve independently of the metadata object. */
  Function child;
  start(&child, f->frontend, f->module, NULL, "resolve", name->start);
  child.locals = 1;
  ZxFunction *fn = output(&child);
  fn->arity = 1;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = TYPE_UNKNOWN;
  uint32_t ctor = window_member(&child, "URL", 0);
  uint32_t args = TEMP(&child, ARRAY, TEMP(&child, LOCAL_GET, 0), string(&child, url));
  uint32_t construct = TEMP(&child, BUILTIN, ZX_BUILTIN_CONSTRUCT);
  uint32_t resolved = TEMP(&child, CALL, construct, ctor, args, ctor);
  EMIT(&child, RETURN, TEMP(&child, GET, resolved, string(&child, "href")));
  finish(&child);
  EMIT(f, SET, meta, string(f, "resolve"), TEMP(f, CLOSURE, child.index));
}

/* Lets the engine's import() give the objects of the modules that MODULE requests. */
static void give_module_objects(Function *f, SourceModule *module) {
  for (ModuleImport *edge = module->requested; edge; edge = edge->next) {
    Function child;
    start(&child, f->frontend, f->module, NULL, "<module object>", 0);
    uint32_t object = cached_object(&child, module->tree, edge->target, 0);
    EMIT(&child, RETURN, object);
    finish(&child);
    EMIT(f, GLOBAL_SET, edge->target->index, edge->target->object_maker - 1,
         TEMP(f, CLOSURE, child.index));
  }
}

/* Resolve against image module IDs. A request for an unlinked file rejects
 * without evaluating any module or accessing the host filesystem. */
static uint32_t computed_namespace(Function *f, Node *n) {
  Frontend *frontend = f->frontend;
  ZxProgram *program = &frontend->runtime->program;
  uint32_t resolve = library_export(f, f->module->javascript_proxy, "deferredRequest");
  uint32_t base = TEMP(f, STRING, program->modules[f->module->index].id);
  uint32_t path = expression(f, n->items);
  uint32_t options = expression(f, n->items->next);
  uint32_t id = TEMP(f, CALL, resolve, base, path, options);
  uint32_t result = undefined(f);
  Words done = {0};
  for (SourceModule *m = frontend->modules; m; m = m->next) {
    if (!m->defer_target || !frontend_javascript(m)) {
      continue;
    }
    uint32_t name = TEMP(f, STRING, program->modules[m->index].id);
    uint32_t match = TEMP(f, ARITH, 6, id, name);
    uint32_t next = EMIT(f, BRANCH, match, 0);
    Symbol target = {.namespace_module = m};
    Node object = {.kind = N_OBJECT,
                   .flags = F_ASYNC | F_IMPORT_DEFER,
                   .symbol = &target,
                   .source = n->source,
                   .start = n->start};
    uint32_t ns = expression_value(f, &object);
    EMIT(f, MOVE, result, ns);
    push(&done, EMIT(f, JUMP, 0));
    output(f)->code[next].args[1] = output(f)->length;
  }
  uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
  EMIT(f, THROW, TEMP(f, CALL, error, string(f, "module is not linked in this image")));
  for (size_t i = 0; i < done.count; i++) {
    output(f)->code[done.data[i]].args[0] = output(f)->length;
  }
  free(done.data);
  return result;
}

/* A function without a name that `using name = ...` registers gets that name. */
static uint32_t named_resource(Function *f, Node *call) {
  Symbol resource = {.name = "[[resource]]",
                     .builtin = -1,
                     .type = frontend_primitive(f->frontend, TYPE_ANY)};
  Node name = {.kind = N_NAME,
               .text = resource.name,
               .symbol = &resource,
               .source = call->source,
               .scope = call->scope,
               .start = call->start};
  Node use = *call;
  use.text = NULL;
  use.items = &name;
  uint32_t slot = local(f, &resource);
  EMIT(f, LOCAL_NEW, slot, named_value(f, call->items, call->text));
  return expression_value(f, &use);
}

static uint32_t expression_value(Function *f, Node *n) {
  if (!n) {
    return undefined(f);
  }
  int built = frontend_builtin(n);
  if (built == ZX_BUILTIN_CREATE_REALM && n->items) {
    return realm_factory(f, n);
  }
  if (built == FRONTEND_RUN_SCRIPT) {
    if (!frontend_javascript(f->module) || f->module->script) {
      source_error(n->source, n->start, "runScript needs a JavaScript module");
    }
    return script_value(f, n, &f->module->scripts);
  }
  if (built == FRONTEND_PROMISE) {
    return TEMP(f, CALL, promise_export(f, "getPromise"));
  }
  if (built == FRONTEND_DISPOSABLE_STACK) {
    return TEMP(f, CALL,
                library_export(f, f->module->javascript_disposable, "getDisposable"));
  }
  if (built == FRONTEND_ASYNC_DISPOSABLE_STACK) {
    return TEMP(f, CALL,
                library_export(f, f->module->javascript_async_disposable,
                               "getAsyncDisposable"));
  }
  if (built == FRONTEND_PROXY) {
    SourceModule *library = f->module->javascript_proxy;
    if (!library) {
      source_error(n->source, n->start, "ECMAScript Proxy adapter is not linked");
    }
    Symbol *getter = frontend_find(library->scope, "getProxy", 0);
    if (!getter) {
      source_error(n->source, n->start, "ECMAScript Proxy adapter has no constructor");
    }
    return TEMP(f, CALL, TEMP(f, GLOBAL_GET, library->index, getter->slot));
  }
  if (frontend_object_method(built) || promise_static(built) ||
      replaceable_static_method(f, n, built)) {
    return member_read(f, n, expression(f, n->a));
  }
  if (built == FRONTEND_DATE) {
    return date_constructor(f);
  }
  if (built == FRONTEND_DATE_PARSE || built == FRONTEND_DATE_UTC ||
      (built == ZX_BUILTIN_NOW && n->kind == N_GET && f->module->javascript_date)) {
    return member_read(f, n, date_constructor(f));
  }
  if (built == FRONTEND_REGEXP) {
    return TEMP(f, CALL, regexp_export(f, "getRegExp"));
  }
  if (built == FRONTEND_REGEXP_ESCAPE) {
    return member_read(f, n, expression(f, n->a));
  }
  if (built == ZX_BUILTIN_PROTOTYPE &&
      (!strcmp(n->a->text, "Date") || frontend_builtin(n->a) == FRONTEND_REGEXP)) {
    return TEMP(f, GET, expression(f, n->a), string(f, "prototype"));
  }
  if (built == ZX_BUILTIN_WELL_KNOWN_SYMBOL) {
    return well_known(f, n->text);
  }
  if (built == ZX_BUILTIN_PROTOTYPE && module_constructor(frontend_builtin(n->a))) {
    return TEMP(f, GET, expression(f, n->a), string(f, "prototype"));
  }
  if (built == ZX_BUILTIN_PROTOTYPE) {
    int kind = prototype_kind(n);
    if (kind >= 0 && !(n->flags & F_NAMED_MEMBER)) {
      f->frontend->dynamic_methods |=
          1u << kind | (kind == SOURCE_VIEW_METHOD ? 1u << SOURCE_ARRAY_METHOD : 0);
      demand_methods(f, kind, NULL);
      note_pattern(f, NULL, NULL);
    }
    demand_prototype(f, !strcmp(n->a->text, "Object")     ? PROTOTYPE_OBJECT
                        : !strcmp(n->a->text, "Function") ? PROTOTYPE_FUNCTION
                        : !strcmp(n->a->text, "Boolean") ||
                                !strcmp(n->a->text, "Symbol") ||
                                !strcmp(n->a->text, "BigInt")
                            ? PROTOTYPE_WRAPPER
                            : PROTOTYPE_COUNT);
    uint32_t get = TEMP(f, BUILTIN, built), key = string(f, n->a->text);
    return TEMP(f, CALL, get, key);
  }
  if (built == ZX_BUILTIN_COUNT || built == ZX_BUILTIN_VALUE_SERVICE_BINDING) {
    source_error(n->source, n->start, "call service directly with a literal name");
  }
  if (built == ZX_BUILTIN_NATIVE_BINDING) {
    source_error(n->source, n->start, "call native directly with a literal name");
  }
  if ((built == ZX_BUILTIN_SYMBOL || built == ZX_BUILTIN_BIGINT) &&
      converts_values(f)) {
    demand_prototype(f, built == ZX_BUILTIN_SYMBOL ? PROTOTYPE_SYMBOL : PROTOTYPE_BIG);
    return value_constructor(f, built);
  }
  if (built == FRONTEND_SYMBOL_KEY_FOR ||
      ((built == ZX_BUILTIN_SYMBOL_FOR || built == ZX_BUILTIN_BIGINT_AS_INT_N ||
        built == ZX_BUILTIN_BIGINT_AS_UINT_N) &&
       converts_values(f))) {
    return TEMP(f, GET, expression(f, n->a), string(f, n->text));
  }
  if (built >= 0) {
    return TEMP(f, BUILTIN, built);
  }
  Node *deletion = n->kind == N_UNARY && !strcmp(n->text, "delete") ? n->a : NULL;
  deletion = frontend_reference(deletion);
  if (deletion && deletion->kind != N_GET && deletion->kind != N_INDEX) {
    if (deletion->kind == N_NAME && strcmp(deletion->text, "[[NewTarget]]")) {
      if (!deletion->symbol) {
        find_global(f, deletion);
      }
      if (deletion->symbol || !deletion->a) {
        /* The receiver is a value, not a variable, under any name it has by now. */
        int receiver =
            !strncmp(deletion->source->text + deletion->start, "this", 4) &&
            (!strcmp(deletion->text, "this") || !strcmp(deletion->text, "globalThis"));
        return TEMP(f, BOOLEAN, !deletion->symbol || receiver);
      }
      Node *member = source_node(n->source, N_GET, n->start);
      member->text = deletion->text;
      member->a = deletion->a;
      member->scope = deletion->scope;
      Node removal = *n;
      removal.a = member;
      return expression(f, &removal);
    }
    /* Non-references still perform their evaluation, including any throw. */
    expression(f, deletion);
    return TEMP(f, BOOLEAN, 1);
  }
  if (deletion || ((n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL) &&
                   chain_optional(n))) {
    Chain chain = {.out = f->registers++, .deletion = deletion};
    uint32_t value = chain_expr(f, deletion ? deletion : n, &chain);
    EMIT(f, MOVE, chain.out, value);
    for (size_t i = 0; i < chain.jumps.count; i++) {
      output(f)->code[chain.jumps.data[i]].args[0] = output(f)->length;
    }
    free(chain.jumps.data);
    return chain.out;
  }
  regexp_constant(f, n);
  switch (n->kind) {
  case N_UNDEFINED:
    return undefined(f);
  case N_NUMBER:
    return number(f, n->target.module_reference ? n->target.module_reference->index
                                                : n->number);
  case N_REGEXP: {
    double shape;
    uint32_t state = regexp_state(f, n, &shape);
    return TEMP(f, CALL, regexp_export(f, "literalRegExp"), state);
  }
  case N_BIGINT: {
    uint32_t fn = TEMP(f, BUILTIN, ZX_BUILTIN_BIGINT);
    return TEMP(f, CALL, fn, string(f, n->text));
  }
  case N_STRING:
    return TEMP(f, STRING, frontend_string(f->frontend, n->text, n->text_length));
  case N_BOOL:
    return TEMP(f, BOOLEAN, (uint32_t)n->number);
  case N_NULL:
    return temporary(f, ZX_OP_NULL, NULL, 0);
  case N_NON_NULL:
  case N_CAST:
    return expression(f, n->a);
  case N_NAME: {
    Symbol *s = frontend_resolve(n->symbol);
    if (s && s->builtin == -2 &&
        (!strcmp(s->name, "isFinite") || !strcmp(s->name, "isNaN"))) {
      return library_export(f, f->module->javascript_predicates, s->name);
    }
    if (s && s->builtin == -2 &&
        (!strcmp(s->name, "Math") || !strcmp(s->name, "JSON") ||
         !strcmp(s->name, "console") || !strcmp(s->name, "parseJson"))) {
      int console = !strcmp(s->name, "console");
      int parse_json = !strcmp(s->name, "parseJson");
      int json = parse_json || !strcmp(s->name, "JSON");
      SourceModule *library = console ? f->module->javascript_console
                              : json  ? f->module->javascript_json
                                      : f->module->javascript_math;
      if (!library) {
        source_error(n->source, n->start, "ECMAScript namespace adapter is not linked");
      }
      Symbol *getter = frontend_find(library->scope,
                                     parse_json ? "parseSafe"
                                     : console  ? "getConsole"
                                     : json     ? "getJSON"
                                                : "getMath",
                                     0);
      if (!getter) {
        source_error(n->source, n->start, "ECMAScript adapter has no namespace");
      }
      uint32_t function = TEMP(f, GLOBAL_GET, library->index, getter->slot);
      return parse_json ? function : TEMP(f, CALL, function);
    }
    if (page_question(f, s)) {
      uint32_t missing = TEMP(f, ARITH, 6, shown_page(f), undefined(f));
      uint32_t known = EMIT(f, BRANCH, missing, 0);
      missing_name(f, n);
      output(f)->code[known].args[1] = output(f)->length;
    }
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER && !strcmp(s->name, "Reflect")) {
      SourceModule *library = f->module->javascript_reflect;
      if (!library) {
        source_error(n->source, n->start, "ECMAScript Reflect adapter is not linked");
      }
      Symbol *getter = frontend_find(library->scope, "getReflect", 0);
      if (!getter) {
        source_error(n->source, n->start,
                     "ECMAScript Reflect adapter has no namespace");
      }
      return TEMP(f, CALL, TEMP(f, GLOBAL_GET, library->index, getter->slot));
    }
    if (s && s->builtin == -2 && !strcmp(s->name, "Iterator")) {
      return TEMP(f, CALL,
                  library_export(f, f->module->javascript_iterator, "getIterator"));
    }
    if (s && s->builtin == -2 && !strcmp(s->name, "ShadowRealm")) {
      /* A shared named intrinsic also backs constructor.prototype references. */
      uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
      return TEMP(f, CALL, get, string(f, "ShadowRealmConstructor"));
    }
    int view_op;
    if (s &&
        ((s->builtin == -2 &&
          (frontend_view_call(n, &view_op) || !strcmp(s->name, "Promise"))) ||
         (s->builtin == FRONTEND_WINDOW_CONSTRUCTOR && !strcmp(s->name, "Function") &&
          javascript_namespace_source(f->module->source.path) && !f->module->script))) {
      uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
      uint32_t proto = TEMP(f, CALL, get, string(f, s->name));
      uint32_t value = TEMP(f, GET, proto, string(f, "constructor"));
      return n->d ? constructor_value(f, n->d->symbol, value) : value;
    }
    if (s && s->builtin == -2 && !strcmp(s->name, "Atomics")) {
      uint32_t ns = TEMP(f, BUILTIN, ZX_BUILTIN_ATOMICS);
      return TEMP(f, CALL, ns);
    }
    if (s && s->builtin == -2 && !strcmp(s->name, "Intl")) {
      return TEMP(f, CALL, library_export(f, f->module->javascript_intl, "getIntl"));
    }
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER && !strcmp(s->name, "eval") &&
        frontend_javascript(f->module) && !f->module->script) {
      return script_value(f, n, &f->module->evals);
    }
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER && !strcmp(s->name, "Temporal")) {
      return TEMP(f, CALL,
                  library_export(f, f->module->javascript_temporal, "getTemporal"));
    }
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER &&
        !strcmp(s->name, "structuredClone") && f->module->javascript_clone) {
      return TEMP(f, CALL, library_export(f, f->module->javascript_clone, "getClone"));
    }
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER && f->module->javascript_escape &&
        (!strcmp(s->name, "escape") || !strcmp(s->name, "unescape"))) {
      return library_export(f, f->module->javascript_escape, s->name);
    }
    if (s && s->builtin == FRONTEND_WINDOW_CONSTRUCTOR &&
        f->module->javascript_encoding && !strncmp(s->name, "Text", 4)) {
      return TEMP(
          f, CALL,
          library_export(f, f->module->javascript_encoding,
                         s->name[4] == 'E' ? "getTextEncoder" : "getTextDecoder"));
    }
    /* The HTML document is a platform import, html.document. Timers and the clock
       are a host service of every runner and stay on the window of the timer host. */
    if (s && s->builtin == -2 && !strcmp(s->name, "document")) {
      return TEMP(f, CALL,
                  TEMP(f, NATIVE, frontend_string(f->frontend, "html.document", 13)));
    }
    if (s && (s->builtin == FRONTEND_WINDOW_MEMBER ||
              s->builtin == FRONTEND_WINDOW_CONSTRUCTOR)) {
      static const char *const timers[] = {"setTimeout",
                                           "setInterval",
                                           "clearTimeout",
                                           "clearInterval",
                                           "requestAnimationFrame",
                                           "cancelAnimationFrame",
                                           "queueMicrotask",
                                           "performance"};
      int timer = 0;
      for (size_t i = 0; i < sizeof timers / sizeof *timers; i++) {
        timer |= !strcmp(s->name, timers[i]);
      }
      uint32_t member = window_member(f, s->name, timer);
      /* Expose the descriptor only when code actually reads the global object.
       * Direct Temporal references must stay independent of the HTML host. */
      if (f->module->javascript_temporal &&
          (!strcmp(s->name, "globalThis") || !strcmp(s->name, "window") ||
           !strcmp(s->name, "self"))) {
        TEMP(f, CALL,
             library_export(f, f->module->javascript_temporal, "installTemporal"),
             member);
      }
      return member;
    }
    if (n->missing_with_name) {
      return missing_name(f, n);
    }
    if (!s && frontend_javascript(f->module) && strcmp(n->text, "super")) {
      return unresolved_name(f, n, 0);
    }
    uint32_t value = read_symbol(f, n->symbol, n);
    return n->d ? constructor_value(f, n->d->symbol, value) : value;
  }
  case N_FUNCTION:
    /* Anonymous ordinary functions have an empty name and a prototype.
     * Arrows and concise methods use the non-constructible lambda form. */
    return closure(f, n,
                   n->flags & F_CLASS ? (n->text ? n->text : "")
                   : constructible(n) ? ""
                                      : NULL);
  case N_ARRAY:
  case N_OBJECT: {
    if (n->kind == N_OBJECT && (n->flags & F_IMPORT_DEFER) && (n->flags & F_ASYNC) &&
        !n->symbol) {
      /* An absent dynamic file rejects the promise at the call site. */
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
      EMIT(f, THROW,
           TEMP(f, CALL, error, string(f, "module is not linked in this image")));
      return undefined(f);
    }
    if (n->kind == N_OBJECT && n->symbol && n->symbol->namespace_module) {
      SourceModule *target = n->symbol->namespace_module;
      if (target->missing_request) {
        reject_missing_request(f, target);
        return undefined(f);
      }
      int defer = n->flags & F_IMPORT_DEFER;
      int use = n->symbol->module_object;
      if (use == MODULE_OBJECT_UNUSED) {
        return undefined(f); /* The module only reads exports by their names. */
      }
      if (defer && (n->flags & F_ASYNC)) {
        Words waiting = {0};
        for (ModuleImport *edge = target->defer_waits; edge; edge = edge->next) {
          SourceModule *dep = edge->target;
          push(&waiting, evaluate_module(f, dep, 0));
        }
        for (size_t i = 0; i < waiting.count; i++) {
          TEMP(f, AWAIT, waiting.data[i]);
        }
        free(waiting.data);
      }
      if (!defer && target->deferred && use != MODULE_OBJECT_USED) {
        uint32_t completion = evaluate_module(f, target, 0);
        if (frontend_javascript(target) || target->waits) {
          TEMP(f, AWAIT, completion);
        }
      }
      if (defer || use) {
        return cached_object(f, n, target, defer);
      }
      uint32_t module = target->index, slot = target->namespace_slot;
      uint32_t cached = TEMP(f, GLOBAL_GET, module, slot);
      uint32_t missing = TEMP(f, ARITH, 6, cached, undefined(f));
      uint32_t skip = EMIT(f, BRANCH, missing, 0);
      Node object = *n;
      object.symbol = NULL;
      uint32_t value = expression(f, &object);
      EMIT(f, GLOBAL_SET, module, slot, value);
      EMIT(f, MOVE, cached, value);
      output(f)->code[skip].args[1] = output(f)->length;
      return cached;
    }
    if (n->kind == N_OBJECT && n->b) {
      /* A literal __proto__: initializer only accepts objects and null.
       * Computed names and shorthand properties use ordinary definitions. */
      uint32_t object = expression(f, n->a), proto = expression(f, n->b);
      uint32_t kind = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), proto);
      uint32_t is_object = TEMP(f, ARITH, 6, kind, string(f, "object"));
      uint32_t is_function = TEMP(f, ARITH, 6, kind, string(f, "function"));
      uint32_t check_function = EMIT(f, BRANCH, is_object, 0);
      uint32_t accepted = EMIT(f, JUMP, 0);
      output(f)->code[check_function].args[1] = output(f)->length;
      uint32_t skip = EMIT(f, BRANCH, is_function, 0);
      output(f)->code[accepted].args[0] = output(f)->length;
      uint32_t set = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_SET_PROTOTYPE);
      TEMP(f, CALL, set, object, proto);
      output(f)->code[skip].args[1] = output(f)->length;
      return object;
    }
    if (n->kind == N_ARRAY && n->b) {
      /* Each template site has one immutable value per module instance. */
      uint32_t module = f->module->index;
      uint32_t slot = f->frontend->runtime->program.modules[module].slots++;
      uint32_t cached = TEMP(f, GLOBAL_GET, module, slot);
      uint32_t missing = TEMP(f, ARITH, 6, cached, undefined(f));
      uint32_t skip = EMIT(f, BRANCH, missing, 0);
      uint32_t cooked = expression(f, n->a), raw = expression(f, n->b);
      uint32_t create = TEMP(f, BUILTIN, ZX_BUILTIN_TEMPLATE_OBJECT);
      uint32_t object = TEMP(f, CALL, create, cooked, raw);
      EMIT(f, GLOBAL_SET, module, slot, object);
      EMIT(f, MOVE, cached, object);
      output(f)->code[skip].args[1] = output(f)->length;
      return cached;
    }
    int spreads = 0, integers = n->kind == N_ARRAY;
    size_t count = 0;
    for (Node *item = n->items; item; item = item->next) {
      if ((item->flags & (F_SPREAD | F_OMITTED)) || (n->kind == N_OBJECT && item->b)) {
        spreads = 1;
      }
      if (item->kind != N_NUMBER || signbit(item->number) ||
          !(item->number <= UINT16_MAX) || item->number != (uint16_t)item->number) {
        integers = 0;
      }
      count++;
    }
    if (!spreads && integers && count >= 512) {
      return integer_array(f, n->items, count);
    }
    if (spreads && n->kind == N_ARRAY) {
      Words entries = {0};
      for (Node *item = n->items; item; item = item->next) {
        if (item->flags & F_SPREAD) {
          push(&entries, list_value(f, expression(f, item->a)));
          push(&entries, TEMP(f, BOOLEAN, 1));
        } else {
          push(&entries, expression(f, item));
          push(&entries, item->flags & F_OMITTED ? undefined(f) : TEMP(f, BOOLEAN, 0));
        }
      }
      uint32_t result = temporary(f, ZX_OP_SPREAD_ARRAY, entries.data, entries.count);
      free(entries.data);
      return result;
    }
    if (spreads && n->kind == N_OBJECT) {
      Words entries = {0};
      for (Node *item = n->items; item; item = item->next) {
        if (item->flags & F_SPREAD) {
          push(&entries, TEMP(f, BOOLEAN, 1));
          // Null and undefined contribute no properties. Reuse the nullish
          // coalescing path so the spread expression is evaluated once.
          Node empty = {.kind = N_OBJECT, .source = item->source, .start = item->start};
          Node source = {.kind = N_BINARY,
                         .source = item->source,
                         .start = item->start,
                         .text = "??",
                         .a = item->a,
                         .b = &empty};
          push(&entries, expression(f, item->flags & F_OPTIONAL ? &source : item->a));
          push(&entries, undefined(f));
        } else {
          push(&entries, TEMP(f, BOOLEAN, 0));
          push(&entries, item->b ? expression(f, item->b) : string(f, item->text));
          push(&entries, named_value(f, item->a, item->b ? NULL : item->text));
        }
      }
      uint32_t result = temporary(f, ZX_OP_SPREAD_OBJECT, entries.data, entries.count);
      free(entries.data);
      return result;
    }
    Words args = {0};
    for (Node *item = n->items; item; item = item->next) {
      uint32_t value = n->kind == N_OBJECT ? named_value(f, item->a, item->text)
                                           : expression(f, item);
      if (n->kind == N_OBJECT) {
        uint32_t key = frontend_name(f->frontend, item->text);
        /* A later initializer replaces the value in the first key's slot.
         * Keep every initializer's side effects and the original key order. */
        size_t i = 0;
        while (i < args.count && args.data[i] != key) {
          i += 2;
        }
        if (i < args.count) {
          args.data[i + 1] = value;
          continue;
        }
        push(&args, key);
      }
      push(&args, value);
    }
    uint32_t result = temporary(f, n->kind == N_ARRAY ? ZX_OP_ARRAY : ZX_OP_OBJECT,
                                args.data, args.count);
    free(args.data);
    return result;
  }
  case N_GET:
  case N_INDEX: {
    double constant;
    if (frontend_math_constant(n, &constant)) {
      return number(f, constant);
    }
    Node *alias = frontend_module_member(n);
    if (alias) {
      return read_symbol(f, alias->symbol, n);
    }
    return member_read(f, n, expression(f, n->a));
  }
  case N_AWAIT: {
    return await_value(f, n->a, expression(f, n->a));
  }
  case N_CALL: {
    if ((n->flags & F_USING_INITIALIZER) && n->text &&
        (n->items->kind == N_FUNCTION || class_function(n->items))) {
      return named_resource(f, n);
    }
    if ((n->flags & F_IMPORT_DEFER) && n->a->kind == N_NAME &&
        !strcmp(n->a->text, "import")) {
      return computed_namespace(f, n);
    }
    if (n->flags & F_IMPORT_ASSET) {
      Node path = {.kind = N_STRING, .text = n->text};
      Node asset = {.kind = N_IMPORT,
                    .flags = F_IMPORT_ASSET,
                    .source = n->source,
                    .start = n->start,
                    .a = &path};
      return resource_import(f, &asset);
    }
    if (f->module->console_text_only && frontend_console_call(n)) {
      return console_line(f, n);
    }
    Node unwrapped = *n, exported, *written = n->a;
    unwrapped.a = frontend_reference(n->a);
    n = &unwrapped;
    if (called_export(f, n, &exported)) {
      unwrapped.a = &exported;
    }
    uint32_t tested;
    if (regexp_search(f, n, &tested)) {
      return tested;
    }
    int op;
    int spreads = 0;
    for (Node *a = n->items; a; a = a->next) {
      spreads |= !!(a->flags & F_SPREAD);
    }
    /* A built-in constructor takes a list of any length as JavaScript does. */
    int js_construct =
        (n->flags & F_CONSTRUCT) &&
        (frontend_javascript(f->module) || (spreads && frontend_builtin(n->a) >= 0));
    int view = frontend_view_call(n->a, &op);
    /* Ordinary calls must reach the constructor's [[Call]] entry, which
     * rejects a missing newTarget before converting the arguments. */
    if (view && (!js_construct || op == ZX_TA_NEW) &&
        (op != ZX_TA_NEW || (n->flags & F_CONSTRUCT))) {
      Words values = {0};
      uint32_t selectors[] = {number(f, view), number(f, op)};
      push(&values, TEMP(f, BUILTIN, ZX_BUILTIN_NUMERIC_ARRAY));
      for (int i = 0; i < 2; i++) {
        push(&values, selectors[i]);
        if (spreads) {
          push(&values, TEMP(f, BOOLEAN, 0));
        }
      }
      if (spreads) {
        spread_operands(f, n, &values);
      }
      for (Node *a = spreads ? NULL : n->items; a; a = a->next) {
        push(&values, expression(f, a));
      }
      uint32_t result = temporary(f, spreads ? ZX_OP_CALL_SPREAD : ZX_OP_CALL,
                                  values.data, values.count);
      free(values.data);
      return result;
    }
    uint32_t adapted = math_operation(f, n);
    if (!adapted) {
      adapted = java_number(f, n);
    }
    if (!adapted) {
      adapted = namespace_call(f, n);
    }
    if (adapted) {
      return adapted;
    }
    int id = frontend_builtin(n->a);
    Symbol *callee_symbol =
        n->a->kind == N_NAME ? frontend_resolve(n->a->symbol) : NULL;
    if (callee_symbol && callee_symbol->builtin == FRONTEND_WINDOW_MEMBER &&
        !strcmp(callee_symbol->name, "import")) {
      Node *specifier = n->items;
      if (!specifier || (specifier->next && specifier->next->next)) {
        source_error(n->source, n->start,
                     "import() requires a specifier and optional options");
      }
      uint32_t load = TEMP(f, BUILTIN, ZX_BUILTIN_DYNAMIC_IMPORT);
      /* The linker can renumber modules when it removes dead dependencies. */
      uint32_t referrer =
          f->module->script || !frontend_javascript(f->module)
              ? number(f, f->module->index)
              : TEMP(f, STRING,
                     f->frontend->runtime->program.modules[f->module->index].id);
      uint32_t path = expression(f, specifier);
      uint32_t options =
          specifier->next ? expression(f, specifier->next) : undefined(f);
      uint32_t loading = TEMP(f, CALL, load, referrer, path, options);
      return f->module->javascript_promise
                 ? TEMP(f, CALL, promise_export(f, "promised"), loading)
                 : loading;
    }
    if (id == ZX_BUILTIN_POW && f->module->language &&
        f->module->language->nan_unit_power && n->items && n->items->next &&
        !n->items->next->next) {
      /* In Java, one or minus one to the power of NaN or infinity is NaN. The
         runner's power is C's and gives one. */
      uint32_t base = expression(f, n->items), power = expression(f, n->items->next);
      uint32_t result = TEMP(f, ARITH, 5, base, power);
      /* Zero, or NaN when the power is NaN or infinite. */
      uint32_t rest = TEMP(f, ARITH, 1, power, power);
      uint32_t special = TEMP(f, ARITH, 7, rest, number(f, 0));
      uint32_t finite = EMIT(f, BRANCH, special, 0);
      uint32_t square = TEMP(f, ARITH, 2, base, base);
      uint32_t one = TEMP(f, ARITH, 6, square, number(f, 1));
      uint32_t other = EMIT(f, BRANCH, one, 0);
      EMIT(f, MOVE, result, rest);
      output(f)->code[finite].args[1] = output(f)->length;
      output(f)->code[other].args[1] = output(f)->length;
      return result;
    }
    if (id == ZX_BUILTIN_NATIVE_BINDING) {
      return native_binding(f, n);
    }
    if (id == ZX_BUILTIN_COUNT || id == ZX_BUILTIN_VALUE_SERVICE_BINDING) {
      Node *name = n->items;
      int valid = name && name->kind == N_STRING && !name->next && name->text_length &&
                  name->text_length <= 63 && name->text[0] >= 'a' &&
                  name->text[0] <= 'z';
      for (size_t i = 1; valid && i < name->text_length; i++) {
        if (!(name->text[i] >= 'a' && name->text[i] <= 'z') &&
            !(name->text[i] >= '0' && name->text[i] <= '9') && name->text[i] != '-') {
          valid = 0;
        }
      }
      if (!valid) {
        source_error(n->source, n->start,
                     "service requires a literal name (lowercase letters, "
                     "digits and hyphens)");
      }
      uint32_t key = frontend_string(f->frontend, name->text, name->text_length);
      return id == ZX_BUILTIN_COUNT ? TEMP(f, SERVICE, key)
                                    : TEMP(f, VALUE_SERVICE, key);
    }
    Words args = {0};
    if ((frontend_object_method(id) || promise_static(id) ||
         replaceable_static_method(f, n->a, id)) &&
        !(n->flags & F_CONSTRUCT)) {
      return call_member(f, n, expression(f, n->a->a), NULL);
    }
    if (!(n->flags & F_CONSTRUCT) &&
        (id == FRONTEND_DATE_PARSE || id == FRONTEND_DATE_UTC ||
         id == FRONTEND_REGEXP_ESCAPE)) {
      return call_member(f, n, expression(f, n->a->a), NULL);
    }
    uint32_t fixed;
    if (id < 0 && fixed_call(f, n, &fixed)) {
      return fixed;
    }
    note_method(f, n);
    note_prototype_call(f, n);
    int method = id < 0 && n->a->kind == N_GET && builtin_method(f, n);
    if (id < 0 && !method && !(n->flags & F_CONSTRUCT) &&
        (n->a->kind == N_GET || n->a->kind == N_INDEX) && needs_receiver(f, n)) {
      return call_member(f, n, expression(f, n->a->a), NULL);
    }
    /* JavaScript new must check the evaluated target, including known builtins.
     * DOMParser uses a host factory. */
    int construct_builtin = (js_construct && id >= 0 && id != ZX_BUILTIN_DOM_PARSER) ||
                            id == FRONTEND_DATE || id == FRONTEND_REGEXP ||
                            id == ZX_BUILTIN_SYMBOL || id == ZX_BUILTIN_BIGINT;
    /* Library constructors require [[Construct]] in typed code too,
     * even when the constructor is reached through a local alias. A cast
     * decides as well: new (f as any)() constructs a function. */
    Type *ctor = (n->flags & F_CONSTRUCT) && id < 0
                     ? frontend_infer(f->frontend, n->scope, written)
                     : NULL;
    if ((n->flags & F_CONSTRUCT) &&
        (construct_builtin ||
         (ctor && ctor->constructor &&
          (ctor->construct_signature || library_class(ctor))) ||
         id == FRONTEND_REGEXP || id == FRONTEND_PROXY ||
         (id >= ZX_BUILTIN_ENCODE_URI && id <= ZX_BUILTIN_DECODE_COMPONENT) ||
         (id >= ZX_BUILTIN_MAP && id <= ZX_BUILTIN_FINALIZATION_REGISTRY) ||
         id == FRONTEND_DISPOSABLE_STACK || id == FRONTEND_ASYNC_DISPOSABLE_STACK ||
         (id < 0 &&
          ((callee_symbol && callee_symbol->builtin == FRONTEND_WINDOW_CONSTRUCTOR) ||
           ctor->kind == TYPE_ANY ||
           (js_construct && !typed_import(n->a) &&
            (!f->module->script || !ctor->constructor)))))) {
      note_table_source(f, n, id);
      /* Read a replaceable static method before the argument list. A getter
       * or replacement constructor must be observed exactly once. */
      int direct_class = id == FRONTEND_DATE || id == FRONTEND_REGEXP;
      uint32_t target =
          id == FRONTEND_DATE ? date_export(f, "newDate")
          : direct_class      ? regexp_export(f, "newRegExp")
          : construct_builtin && n->a->kind == N_GET && id != ZX_BUILTIN_PROTOTYPE
              ? member_read(f, n->a, expression(f, n->a->a))
              : expression(f, n->a);
      Node list = {.kind = N_ARRAY,
                   .items = n->items,
                   .source = n->source,
                   .start = n->start,
                   .scope = n->scope};
      uint32_t values = expression(f, &list);
      if (direct_class) {
        return TEMP(f, CALL, target, values);
      }
      uint32_t construct = TEMP(f, BUILTIN, ZX_BUILTIN_CONSTRUCT);
      uint32_t instance = TEMP(f, CALL, construct, target, values, target);
      if (callee_symbol && callee_symbol->builtin == -2 &&
          !strcmp(callee_symbol->name, "ShadowRealm") && n->a->items) {
        /* Keep the script table private, separate from user arguments and
         * ordinary instance properties, even with a spread argument. */
        uint32_t link = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
        uint32_t scripts = indirect_eval(f, n->a, 1);
        return TEMP(f, CALL, link, string(f, "ShadowRealm"), instance, scripts,
                    realm_start(f, n->a, NULL));
      }
      return instance;
    }
    if (spreads) {
      uint32_t callee = expression(f, method ? n->a->a : n->a);
      if (method) {
        callee = method_owner(f, n, callee);
      }
      if (f->lua_library && enumeration_method(id)) {
        /* Expand the entire argument list before viewing the first value. */
        Node list = {.kind = N_ARRAY,
                     .items = n->items,
                     .source = n->source,
                     .start = n->start,
                     .scope = n->scope};
        uint32_t values = expression(f, &list);
        uint32_t first = TEMP(f, GET, values, number(f, 0));
        return TEMP(f, CALL, callee,
                    TEMP(f, CALL, lua_bridge(f, "foreign_view"), first));
      }
      Words pairs = {0};
      spread_operands(f, n, &pairs);
      uint32_t result;
      if (method) {
        Words all = {0};
        push(&all, callee);
        push(&all, frontend_name(f->frontend, n->a->text));
        for (size_t i = 0; i < pairs.count; i++) {
          push(&all, pairs.data[i]);
        }
        result = temporary(f, ZX_OP_METHOD_SPREAD, all.data, all.count);
        free(all.data);
      } else {
        Words all = {0};
        push(&all, callee);
        for (size_t i = 0; i < pairs.count; i++) {
          push(&all, pairs.data[i]);
        }
        result = temporary(f, ZX_OP_CALL_SPREAD, all.data, all.count);
        free(all.data);
      }
      free(pairs.data);
      return result;
    }
    uint32_t callee;
    if (id == FRONTEND_PROMISE && !frontend_javascript(f->module)) {
      callee = promise_export(f, "create");
    } else {
      callee =
          !method && unconverted_operands(f, n, id) ? TEMP(f, BUILTIN, id)
          : (id == ZX_BUILTIN_SYMBOL || id == ZX_BUILTIN_BIGINT) && converts_values(f)
              ? value_constructor(f, id)
              : expression(f, method ? n->a->a : n->a);
      if (method) {
        callee = method_owner(f, n, callee);
      }
    }
    /* A plain identifier calling a capture-free function declaration that no
       write in the module can rebind calls the emitted function by id. */
    uint32_t direct =
        direct_callee(f, callee_symbol, method, spreads, n->flags & F_OPTIONAL);
    push(&args, direct ? direct : callee);
    if (method) {
      push(&args, frontend_name(f->frontend, n->a->text));
    }
    for (Node *a = n->items; a; a = a->next) {
      uint32_t value = expression(f, a);
      push(&args, value);
    }
    /* A mixed program enumerates the public table, never the storage slots.
     * Evaluate every argument first, including side effects on the table. */
    if (f->lua_library && n->items && enumeration_method(id)) {
      args.data[1] = TEMP(f, CALL, lua_bridge(f, "foreign_view"), args.data[1]);
    }
    Type *fn = NULL;
    if (id < 0 && !method &&
        !(n->a->kind == N_GET && n->a->a->type && n->a->a->type->name &&
          (!strcmp(n->a->a->type->name, "Date") ||
           !strcmp(n->a->a->type->name, "ArrayIterator")))) {
      fn = frontend_infer(f->frontend, n->scope, n->a);
      size_t fixed = fn->takes_arguments ? 0 : fn->arity - (fn->rest ? 1 : 0);
      for (size_t i = args.count - 1; i < fixed; i++) {
        push(&args, undefined(f));
      }
      /* A direct call must match the declared signature exactly; a site the
         linked graph cannot prove stays a dynamic call. */
      if (direct && !direct_arguments(f, fn, &args, direct)) {
        args.data[0] = callee;
        direct = 0;
      }
    } else if (direct) {
      args.data[0] = callee;
      direct = 0;
    }
    uint32_t result = temporary(f,
                                direct   ? ZX_OP_DIRECT
                                : method ? ZX_OP_METHOD
                                         : ZX_OP_CALL,
                                args.data, args.count);
    free(args.data);
    if ((n->flags & F_CONSTRUCT) &&
        (id == ZX_BUILTIN_BOOLEAN || id == ZX_BUILTIN_NUMBER || id == 2)) {
      uint32_t box = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT);
      return TEMP(f, CALL, box, result);
    }
    return result;
  }
  case N_BINARY: {
    const char *op = n->text;
    if (!(n->flags & F_TEMPLATE) && converting_operator(op)) {
      note_conversion(f, n->a);
      note_conversion(f, n->b);
    } else if (!strcmp(op, "in")) {
      note_prototype_member(f, n->b, n->a->kind == N_STRING ? n->a->text : NULL);
    }
    if (n->flags & F_TEMPLATE) {
      /* Template substitutions use ToString, whereas + first requests the
       * default primitive hint. The prefix is always a primitive string. */
      Words args = {0};
      template_parts(f, n, &args);
      uint32_t text = args.count > 2 ? temporary(f, ZX_OP_METHOD, args.data, args.count)
                                     : args.data[0];
      free(args.data);
      return text;
    }
    if (!strcmp(op, ",")) {
      expression(f, n->a);
      return expression(f, n->b);
    }
    if (!strcmp(op, "instanceof")) {
      /* Host constructors provide an identity check for their native receivers. */
      uint32_t value = expression(f, n->a);
      int id = frontend_builtin(n->b);
      Symbol *owner = n->b->kind == N_NAME ? frontend_resolve(n->b->symbol) : NULL;
      int library = id == FRONTEND_DISPOSABLE_STACK ||
                    id == FRONTEND_ASYNC_DISPOSABLE_STACK ||
                    (owner && owner->builtin == -2 && !strcmp(owner->name, "Iterator"));
      if (id == ZX_BUILTIN_BOOLEAN || id == ZX_BUILTIN_NUMBER || id == 2) {
        uint32_t check = TEMP(f, BUILTIN, ZX_BUILTIN_BOXED_IS);
        return TEMP(f, CALL, check, value, number(f, id));
      }
      /* Any object can have the parent of errors in JavaScript. */
      if (ZX_ERROR_CONSTRUCTOR(id) && !frontend_javascript(f->module)) {
        uint32_t check = TEMP(f, BUILTIN, ZX_BUILTIN_IS_ERROR),
                 target = TEMP(f, BUILTIN, id);
        return TEMP(f, CALL, check, value, target);
      }
      /* JavaScript subclasses need the full prototype chain via @@hasInstance. */
      if (!frontend_javascript(f->module) &&
          ((id >= ZX_BUILTIN_MAP && id <= ZX_BUILTIN_FINALIZATION_REGISTRY) ||
           id == ZX_BUILTIN_ARRAY || id == FRONTEND_DATE || id == FRONTEND_REGEXP)) {
        uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_GET_PROTOTYPE_OF);
        uint32_t expected = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
        uint32_t proto = TEMP(f, CALL, get, value);
        uint32_t target =
            id == FRONTEND_DATE || id == FRONTEND_REGEXP
                ? TEMP(f, GET, expression(f, n->b), string(f, "prototype"))
                : TEMP(f, CALL, expected, string(f, n->b->text));
        return TEMP(f, ARITH, 6, proto, target);
      }
      uint32_t constructor = expression(f, n->b);
      Type *target = frontend_infer(f->frontend, n->scope, n->b);
      /* A constructor of any type can be a class with a test of its own or not. */
      int untyped =
          (target->kind == TYPE_ANY && (!frontend_javascript(f->module) ||
                                        (f->module->tree->flags & F_WEB_SCRIPT))) ||
          (owner && owner->builtin == FRONTEND_WINDOW_CONSTRUCTOR);
      uint32_t out = 0, tested = 0;
      if (untyped) {
        out = TEMP(f, GET, constructor, string(f, "@@hasInstance"));
        uint32_t own = EMIT(f, BRANCH, is_nothing(f, out), 0);
        uint32_t others = EMIT(f, JUMP, 0);
        output(f)->code[own].args[1] = output(f)->length;
        EMIT(f, MOVE, out, TEMP(f, CALL, out, value));
        tested = EMIT(f, JUMP, 0);
        output(f)->code[others].args[0] = output(f)->length;
      }
      int view_op;
      if (frontend_javascript(f->module) || untyped || id == FRONTEND_PROMISE ||
          library || id == ZX_BUILTIN_SYMBOL || id == ZX_BUILTIN_BIGINT ||
          frontend_has_instance_method(n->b->type) || target->construct_signature ||
          library_class(target) || (owner && frontend_view_call(n->b, &view_op))) {
        /* InstanceofOperator invokes the actual symbol method with the
         * right operand as this, then coerces its result to boolean. */
        uint32_t key = well_known(f, "hasInstance");
        uint32_t test = TEMP(f, GET, constructor, key);
        uint32_t missing = is_nothing(f, test);
        uint32_t present = EMIT(f, BRANCH, missing, 0);
        uint32_t kind =
            TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), constructor);
        uint32_t callable =
            TEMP(f, ARITH, binary_id("==="), kind, string(f, "function"));
        uint32_t invalid = TEMP(f, UNARY, 0, callable);
        uint32_t valid = EMIT(f, BRANCH, invalid, 0);
        uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
        EMIT(f, THROW,
             TEMP(f, CALL, error,
                  string(f, "Right operand of instanceof is not callable")));
        output(f)->code[valid].args[1] = output(f)->length;
        uint32_t intrinsic = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
        uint32_t proto = TEMP(f, CALL, intrinsic, string(f, "Function"));
        EMIT(f, MOVE, test, TEMP(f, GET, proto, key));
        output(f)->code[present].args[1] = output(f)->length;
        uint32_t apply = TEMP(f, BUILTIN, ZX_BUILTIN_CALL_THIS);
        uint32_t arguments = TEMP(f, ARRAY, value);
        uint32_t result = TEMP(f, CALL, apply, test, constructor, arguments);
        result = TEMP(f, UNARY, 0, TEMP(f, UNARY, 0, result));
        if (untyped) {
          EMIT(f, MOVE, out, result);
          output(f)->code[tested].args[0] = output(f)->length;
          return out;
        }
        return result;
      }
      uint32_t check = TEMP(f, GET, constructor, string(f, "@@hasInstance"));
      return TEMP(f, CALL, check, value);
    }
    size_t length = strlen(op);
    int assignment = parse_assignment_operator(op);
    /* Array length assignments convert the value even for a plain store. */
    if (assignment && (n->a->kind == N_GET || n->a->kind == N_INDEX)) {
      const char *key = member_name(n->a);
      if (key && !strcmp(key, "length")) {
        Node *base = n->a->a;
        int kind = frontend_kind(frontend_infer(f->frontend, base->scope, base));
        if (kind == ZX_ARRAY || kind >= TYPE_ANY) {
          note_conversion(f, n->b);
        }
      }
    }
    if (assignment && (n->a->kind == N_ARRAY || n->a->kind == N_OBJECT)) {
      uint32_t value = expression(f, n->b);
      bind_pattern(f, n->a, value,
                   frontend_javascript(f->module) ? BIND_ASSIGN : BIND_EXISTING);
      return value;
    }
    if (!strncmp(op, "&&", 2) || !strncmp(op, "||", 2) || !strncmp(op, "??", 2)) {
      Reference ref = {0};
      if (assignment) {
        ref = reference(f, n->a);
      }
      uint32_t left = assignment ? read_reference(f, &ref) : expression(f, n->a),
               out = TEMP(f, MOVE, left), test = left;
      if (op[0] == '|') {
        test = TEMP(f, UNARY, 0, left);
      }
      if (op[0] == '?') {
        uint32_t null = temporary(f, ZX_OP_NULL, NULL, 0), absent = undefined(f),
                 a = TEMP(f, ARITH, 6, left, null), b = TEMP(f, ARITH, 6, left, absent);
        test = TEMP(f, MOVE, a);
        uint32_t skip = EMIT(f, BRANCH, a, 0), done = EMIT(f, JUMP, 0);
        output(f)->code[skip].args[1] = output(f)->length;
        EMIT(f, MOVE, test, b);
        output(f)->code[done].args[0] = output(f)->length;
      }
      uint32_t skip = EMIT(f, BRANCH, test, 0);
      uint32_t right = assignment && ref.symbol && !(n->flags & F_GROUPED_TARGET)
                           ? named_value(f, n->b, binding_name(ref.node))
                           : expression(f, n->b);
      if (assignment) {
        write_reference(f, ref, right);
      }
      EMIT(f, MOVE, out, right);
      output(f)->code[skip].args[1] = output(f)->length;
      return out;
    }
    if (assignment) {
      Reference ref = reference(f, n->a);
      const char *name = strcmp(op, "=") || (n->flags & F_GROUPED_TARGET) ? NULL
                         : ref.symbol               ? binding_name(ref.node)
                         : n->flags & F_FIELD_VALUE ? n->a->text
                                                    : NULL;
      uint32_t left = strcmp(op, "=") ? read_reference(f, &ref) : 0,
               right = named_value(f, n->b, name), value = right;
      if (strcmp(op, "=")) {
        char operator[8];
        memcpy(operator, op, length - 1);
        operator[length - 1] = 0;
        int id = binary_id(operator);
        if (id < 0) {
          source_error(n->source, n->start, "unsupported assignment operator");
        }
        value = binary_value(f, n, id, left, right);
      }
      write_reference(f, ref, value);
      return value;
    }
    int id = binary_id(op);
    if (id < 0) {
      source_error(n->source, n->start,
                   "unsupported operator %s; use strict equality and explicit "
                   "numeric operations",
                   op);
    }
    uint32_t tested = typeof_test(f, n);
    if (tested) {
      return tested;
    }
    uint32_t a = expression(f, n->a), b = expression(f, n->b);
    if (!strcmp(op, "in")) {
      return property_read(f, b, a, 1);
    }
    return binary_value(f, n, id, a, b);
  }
  case N_UNARY:
  case N_POSTFIX: {
    if (!strcmp(n->text, "+") || !strcmp(n->text, "-") || !strcmp(n->text, "~") ||
        !strcmp(n->text, "++") || !strcmp(n->text, "--")) {
      note_conversion(f, n->a);
    }
    if (n->kind == N_UNARY && n->a->kind == N_NUMBER &&
        (!strcmp(n->text, "-") || !strcmp(n->text, "+"))) {
      return number(f, n->text[0] == '-' ? -n->a->number : n->a->number);
    }
    if (!strcmp(n->text, "++") || !strcmp(n->text, "--")) {
      Reference ref = reference(f, n->a);
      uint32_t before = read_reference(f, &ref), one = number(f, 1);
      OperandRule rule = operator_rule(f, n);
      if (!ecmascript_operators(f->module)) {
        numeric_operand(f, before, &one);
      } else if (rule.rules == RULES_OPERATORS) {
        before = TEMP(f, UNARY, 2, before, rule_function(f, rule));
        bigint_unit(f, before, one);
      } else if (rule.rules) {
        before = TEMP(f, UNARY, 2, before, rule_function(f, rule));
      }
      uint32_t next = TEMP(f, ARITH, !strcmp(n->text, "++") ? 0 : 1, before, one);
      write_reference(f, ref, next);
      return n->kind == N_POSTFIX ? before : next;
    }
    if (!strcmp(n->text, "typeof") && n->a->kind == N_NAME &&
        (frontend_javascript(f->module) ||
         page_question(f, frontend_resolve(n->a->symbol)))) {
      Symbol *s = n->a->symbol;
      if (!s) {
        find_global(f, n->a);
        return n->a->a ? TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME),
                              unresolved_name(f, n->a, 1))
                       : string(f, "undefined");
      }
      Symbol *asked = frontend_resolve(s);
      if (page_question(f, asked)) {
        /* An answer about the page itself needs none of its members. */
        int page = !strcmp(asked->name, "window") || !strcmp(asked->name, "document") ||
                   !strcmp(asked->name, "self");
        uint32_t missing = TEMP(f, ARITH, 6, shown_page(f), undefined(f));
        uint32_t skip = EMIT(f, BRANCH, missing, 0), out = f->registers++;
        EMIT(f, MOVE, out, string(f, "undefined"));
        uint32_t done = EMIT(f, JUMP, 0);
        output(f)->code[skip].args[1] = output(f)->length;
        uint32_t type = page ? string(f, "object")
                             : TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME),
                                    expression(f, n->a));
        EMIT(f, MOVE, out, type);
        output(f)->code[done].args[0] = output(f)->length;
        return out;
      }
      /* Before execution a script's global names are still unresolvable. */
      if (s->lexical_ready && s->scope == f->module->scope->parent) {
        uint32_t value = TEMP(f, GLOBAL_GET, s->module->index, s->slot);
        return TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), value);
      }
    }
    if (!strcmp(n->text, "[[ClassInstance]]") || !strcmp(n->text, "[[ClassParent]]")) {
      return class_marker(f, n);
    }
    uint32_t value = expression(f, n->a);
    if (!strcmp(n->text, "[[PrivateBrandReceiver]]")) {
      require_object_coercible(f, value);
      uint32_t tag = TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME), value);
      uint32_t object = TEMP(f, ARITH, binary_id("==="), tag, string(f, "object"));
      uint32_t function = TEMP(f, ARITH, binary_id("==="), tag, string(f, "function"));
      uint32_t valid = TEMP(f, ARITH, 7, object, function);
      uint32_t invalid = EMIT(f, BRANCH, valid, 0);
      uint32_t done = EMIT(f, JUMP, 0);
      output(f)->code[invalid].args[1] = output(f)->length;
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
      EMIT(f, THROW,
           TEMP(f, CALL, error, string(f, "Private brand receiver must be an object")));
      output(f)->code[done].args[0] = output(f)->length;
      return value;
    }
    if (!strncmp(n->text, "[[Generator", 11) && n->a->kind == N_ARRAY) {
      static const char *const steps[] = {"Request", "Take", "Answer", "Refuse"};
      for (size_t i = 0; i < sizeof steps / sizeof *steps; i++) {
        if (!strncmp(n->text + 11, steps[i], strlen(steps[i]))) {
          char name[24];
          snprintf(name, sizeof name, "generator%s", steps[i]);
          return TEMP(f, CALL, promise_export(f, name), value);
        }
      }
    }
    if (!strcmp(n->text, "[[InvalidTarget]]")) {
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
      EMIT(f, THROW,
           TEMP(f, CALL, error,
                string(f, "Invalid left-hand side of an assignment expression")));
      return value;
    }
    if (!strcmp(n->text, "[[GeneratorExecutingError]]")) {
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_ERROR);
      return TEMP(f, CALL, error, string(f, "Generator is already executing"));
    }
    if (!strcmp(n->text, "[[DerivedThis]]")) {
      uint32_t missing = TEMP(f, ARITH, 6, value, undefined(f));
      uint32_t ready = EMIT(f, BRANCH, missing, 0);
      uint32_t error = TEMP(f, BUILTIN, ZX_BUILTIN_REFERENCE_ERROR);
      EMIT(f, THROW, TEMP(f, CALL, error, string(f, "Must call super before this")));
      output(f)->code[ready].args[1] = output(f)->length;
      return value;
    }
    if (!strcmp(n->text, "[[PatternIterator]]")) {
      return pattern_iterator(f, value);
    }
    if (!strcmp(n->text, "[[PatternStep]]")) {
      return pattern_step(f, value, n->flags & F_REST, n->flags & F_OMITTED);
    }
    if (!strcmp(n->text, "[[PatternClose]]")) {
      pattern_close(f, value);
      return undefined(f);
    }
    if (!strcmp(n->text, "[[PatternObjectRest]]")) {
      Words keys = {0};
      for (Node *key = n->items; key; key = key->next) {
        push(&keys, key->c ? expression(f, key->c) : 0);
      }
      uint32_t rest = object_rest(f, n, value, keys.data);
      free(keys.data);
      return rest;
    }
    if (!strcmp(n->text, "[[RequireObjectCoercible]]")) {
      require_object_coercible(f, value);
      return value;
    }
    if (!strcmp(n->text, "[[ToPropertyKey]]")) {
      return property_key(f, value);
    }
    if (!strcmp(n->text, "[[ClassTest]]")) {
      uint32_t test = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
      return TEMP(f, CALL, test, string(f, "Instance"), expression(f, n->items), value);
    }
    int heritage = !strcmp(n->text, "[[ClassHeritage]]");
    if (heritage || !strcmp(n->text, "[[ClassPrototype]]")) {
      uint32_t get = TEMP(f, BUILTIN, ZX_BUILTIN_PROTOTYPE);
      uint32_t prototype = TEMP(f, CALL, get, string(f, "ClassPrototype"), value);
      return heritage ? TEMP(f, ARRAY, value, prototype) : prototype;
    }
    if (!strcmp(n->text, "void")) {
      return undefined(f);
    }
    if (!strcmp(n->text, "typeof")) {
      uint32_t fn = TEMP(f, BUILTIN, ZX_BUILTIN_TYPE_NAME);
      return TEMP(f, CALL, fn, value);
    }
    int id = !strcmp(n->text, "!")   ? 0
             : !strcmp(n->text, "-") ? 1
             : !strcmp(n->text, "+") ? 2
                                     : 3;
    OperandRule rule = operator_rule(f, n);
    return rule.rules ? TEMP(f, UNARY, (uint32_t)id, value, rule_function(f, rule))
                      : TEMP(f, UNARY, (uint32_t)id, value);
  }
  case N_CONDITIONAL: {
    uint32_t test = expression(f, n->a), skip = EMIT(f, BRANCH, test, 0),
             out = f->registers++, a = expression(f, n->b);
    EMIT(f, MOVE, out, a);
    uint32_t done = EMIT(f, JUMP, 0);
    output(f)->code[skip].args[1] = output(f)->length;
    uint32_t b = expression(f, n->c);
    EMIT(f, MOVE, out, b);
    output(f)->code[done].args[0] = output(f)->length;
    return out;
  }
  case N_JSX:
    return jsx(f, n);
  default:
    source_error(n->source, n->start, "unsupported expression in lowering");
  }
}

static void allocate_pattern(Function *f, Node *n, int renew) {
  if (n->kind == N_NAME) {
    Location *binding = local_binding(f, n->symbol);
    uint32_t value = renew ? TEMP(f, LOCAL_GET, binding->slot) : undefined(f);
    EMIT(f, LOCAL_NEW, binding->slot, value);
    if (!renew && frontend_javascript(f->module) && n->text[0] != '#' &&
        strncmp(n->text, "[[", 2)) {
      binding->pending = 1;
      /* Re-entered blocks need a fresh flag before creating any closures.
       * Elsewhere a fresh frame already provides an undefined local. */
      if (f->loop) {
        Symbol *flag = lexical_flag(f, binding->symbol, 0);
        if (flag) {
          EMIT(f, LOCAL_NEW, local(f, flag), value);
        }
      }
    }
  } else {
    for (Node *b = n->items; b; b = b->next) {
      if (b->kind != N_EMPTY) {
        allocate_pattern(f, b->a, renew);
      }
    }
  }
}

static void block_declarations(Function *f, Node *node, int global) {
  /* The functions of a module capture nothing: their names are its slots. Give
     each its index first, so that calls to itself and to later ones are direct. */
  if (global && !frontend_javascript(f->module)) {
    for (Node *n = node->items; n; n = n->next) {
      if (n->kind == N_FUNCTION && n->symbol->declaration == n && n->symbol->module &&
          !(n->flags & (F_ASYNC | F_GENERATOR))) {
        n->target.function_index = reserve_function(f->frontend);
        n->direct_ready = DIRECT_RESERVED;
      }
    }
  }
  if (!global) {
    for (Node *n = node->items; n; n = n->next) {
      /* A function in the script of an eval assigns its caller's variable. */
      if (n->kind == N_FUNCTION && !n->symbol->module && !n->symbol->alias &&
          n->symbol->declaration == n) {
        uint32_t slot = local(f, n->symbol), value = undefined(f);
        EMIT(f, LOCAL_NEW, slot, value);
      }
      if (n->kind == N_VARIABLES && !(n->flags & F_VAR)) {
        for (Node *b = n->items; b; b = b->next) {
          allocate_pattern(f, b->a, 0);
        }
      }
    }
  }
  for (Node *n = node->items; n; n = n->next) {
    if (n->kind == N_FUNCTION && n->symbol->declaration == n) {
      uint32_t first = output(f)->length;
      uint32_t value = closure(f, n, n->text ? n->text : "default");
      if (n->symbol->holder) {
        declare_script_function(f, n->symbol, value);
        continue;
      }
      write_symbol(f, n->symbol, value, n);
      if (global && !f->module->script) {
        unread_range(f, n->symbol, first);
      }
    }
  }
}

/* Whether a statement drops values that can be large: a block of its own ends, or a
 * variable becomes nothing. The next turn of a loop overwrites its values anyway. */
static int drops_values(Function *f, Node *n) {
  for (Loop *loop = f->loop; loop; loop = loop->parent) {
    if (!loop->is_switch) {
      return 0;
    }
  }
  if (n->kind == N_BLOCK) {
    return 1;
  }
  n = n->kind == N_EXPR ? n->a : n;
  if (n->kind != N_BINARY || strcmp(n->text, "=") || n->a->kind != N_NAME) {
    return 0;
  }
  return n->b->kind == N_NULL || n->b->kind == N_UNDEFINED ||
         (n->b->kind == N_NAME && !strcmp(n->b->text, "undefined"));
}

static void statement_list(Function *f, Node *first, int global) {
  uint32_t mark = f->registers;
  Symbol *class = NULL; /* The last declared one, if it can be left out. */
  Node *constructor = NULL;
  for (Node *n = first; n; n = n->next) {
    if (n->kind == N_FUNCTION) {
      continue;
    }
    uint32_t start = output(f)->length;
    statement(f, n, global);
    if (f->registers > mark && drops_values(f, n)) {
      EMIT(f, CLEAR, mark, f->registers - mark);
    }
    if (global && !f->module->script) {
      if (!(n->flags & F_CLASS_PART)) {
        class = pure_class(n) ? frontend_resolve(n->items->a->symbol) : NULL;
        constructor = class && fixed_methods(f->module) ? n->items->b : NULL;
      }
      unread_range(f, class ? class : owning_variable(f, n), start);
      /* A direct call of the constructor does not read the variable. */
      if (constructor && start < output(f)->length) {
        demand_range(f, (SourceMethodRange){start, output(f)->length},
                     constructor->target.function_index);
      }
    }
  }
}

static void block_statements(Function *f, Node *node, int global) {
  if (global && node->d && frontend_javascript(f->module)) {
    /* Run module-level using cleanup after all module statements, without
     * introducing a local scope around exported bindings. */
    statement(f, node->items, 1);
    Node guard = *node->d;
    guard.a = node;
    statement(f, &guard, 1);
    return;
  }
  statement_list(f, node->items, global);
}

static void block(Function *f, Node *node, int global) {
  block_declarations(f, node, global);
  block_statements(f, node, global);
}

static void patch_loop(Function *f, Loop *loop, uint32_t step) {
  for (size_t i = 0; i < loop->breaks.count; i++) {
    output(f)->code[loop->breaks.data[i]].args[0] = output(f)->length;
  }
  for (size_t i = 0; i < loop->continues.count; i++) {
    output(f)->code[loop->continues.data[i]].args[0] = step;
  }
  free(loop->breaks.data);
  free(loop->continues.data);
  f->loop = loop->parent;
}

/* What the import of a binary file yields: the resource, its URL or its number. */
static uint32_t resource_value(Function *f, Node *n, uint32_t index) {
  uint32_t value = TEMP(f, RESOURCE, index);
  if (n->flags & F_IMPORT_URL) {
    return TEMP(f, GET, value, string(f, "url"));
  }
  if (n->flags & F_IMPORT_ASSET) {
    return TEMP(f, ARITH, binary_id("+"),
                TEMP(f, GET, value, string(f, "__ziranResource")),
                number(f, ZX_ASSET_NUMBER));
  }
  return value;
}

static uint32_t resource_import(Function *f, Node *n) {
  /* An embedded HTML stylesheet has a literal body in place of a path. */
  if (n->b) {
    uint32_t value = expression(f, n->b);
    uint32_t fn = TEMP(f, BUILTIN, ZX_BUILTIN_STYLESHEET);
    TEMP(f, CALL, fn, value);
    return undefined(f);
  }
  if (!n->a) {
    return undefined(f);
  }
  const char *file = n->a->text, *extension = strrchr(file, '.');
  int embedded = n->flags & F_IMPORT_RESOURCE;
  int text = (n->flags & F_IMPORT_TEXT) ||
             (!embedded && extension && !strcmp(extension, ".txt"));
  int css = !text && extension && !strcmp(extension, ".css");
  int resource = embedded || (!text && binary_resource_mime(file));
  if (!text && !css && !resource) {
    return undefined(f);
  }
  SourceAsset *asset =
      frontend_asset(f->frontend, n->source, n->start, file, text, css);
  if (!asset) {
    return undefined(f);
  }
  uint32_t value =
      resource ? resource_value(f, n, asset->index) : TEMP(f, STRING, asset->index);
  if (css) {
    uint32_t fn = TEMP(f, BUILTIN, ZX_BUILTIN_STYLESHEET);
    TEMP(f, CALL, fn, value);
  } else if (n->items) {
    write_symbol(f, n->items->a->symbol, value, n);
  }
  return value;
}

static uint32_t iterator_step(Function *f, Node *n, uint32_t iterator,
                              uint32_t method) {
  /* The compiler's generator closures have an explicit optional resume slot. */
  Type *source = n->b->type;
  if (!frontend_javascript(f->module) && source && source->name &&
      (!strcmp(source->name, "Generator") || !strcmp(source->name, "AsyncGenerator"))) {
    uint32_t record = TEMP(f, CALL, method, undefined(f));
    return n->flags & F_ASYNC ? await_value(f, NULL, record) : record;
  }
  return iterator_call(f, iterator, method, n->flags & F_ASYNC);
}

/* Keep IteratorStep outside the close region. Once value was retrieved,
 * a failure in binding or in the loop body must also run IteratorClose.
 * One protected loop, rather than a closure per iteration, keeps continue
 * and normal exhaustion on the direct branch path. */
static uint32_t iterator_loop(Function *f, Node *n, Symbol *iter, Symbol *active,
                              Symbol *sync) {
  Function child;
  start(&child, f->frontend, f->module, f, "<for of>", n->start);
  child.tries = f->tries + 1;
  Loop loop = {.parent = f->loop, .label = n->text, .tries = child.tries};
  child.loop = &loop;
  uint32_t iterator = read_symbol(&child, iter, n);
  uint32_t next = TEMP(&child, GET, iterator, string(&child, "next"));
  uint32_t step = output(&child)->length;
  write_symbol(&child, active, TEMP(&child, BOOLEAN, 0), n);
  /* Keep the original next method and close region. A successful pull has
     consumed exactly one item. On a miss only IteratorStep may advance. */
  uint32_t pull = 0, ready = 0;
  if (!(n->flags & F_ASYNC)) {
    pull = TEMP(&child, GUARDED, ZX_GUARD_ITER_VALUE, next, iterator);
    uint32_t missing = TEMP(&child, ARITH, binary_id("==="), pull, undefined(&child));
    ready = EMIT(&child, BRANCH, missing, 0);
  }
  uint32_t record = iterator_step(&child, n, iterator, next);
  uint32_t done = TEMP(&child, GET, record, string(&child, "done"));
  uint32_t more = TEMP(&child, UNARY, 0, done);
  uint32_t exhausted = EMIT(&child, BRANCH, more, 0);
  uint32_t item = TEMP(&child, GET, record, string(&child, "value"));
  if (ready) {
    EMIT(&child, MOVE, pull, item);
    output(&child)->code[ready].args[1] = output(&child)->length;
    item = pull;
  }
  if (sync) {
    uint32_t skip = EMIT(&child, BRANCH, read_symbol(&child, sync, n), 0);
    /* A promise that rejects closes the iterator too. */
    write_symbol(&child, active, TEMP(&child, BOOLEAN, 1), n);
    EMIT(&child, MOVE, item, await_value(&child, NULL, item));
    output(&child)->code[skip].args[1] = output(&child)->length;
  }
  write_symbol(&child, active, TEMP(&child, BOOLEAN, 1), n);
  Node *pattern = n->a->items->a;
  if (!(n->a->flags & F_VAR)) {
    allocate_pattern(&child, pattern, 0);
  }
  bind_pattern(&child, pattern, item,
               (n->a->flags & F_VAR) ? BIND_EXISTING : BIND_LOCAL);
  statement(&child, n->d, 0);
  EMIT(&child, JUMP, step);
  output(&child)->code[exhausted].args[1] = output(&child)->length;
  patch_loop(&child, &loop, step);
  finish(&child);
  return close_child(f, &child, n);
}

static uint32_t iterator_close(Function *f, Node *n, Symbol *iter) {
  Function child;
  start(&child, f->frontend, f->module, f, "<iterator close>", n->start);
  uint32_t iterator = read_symbol(&child, iter, n);
  uint32_t close = TEMP(&child, GET, iterator, string(&child, "return"));
  uint32_t present = TEMP(&child, UNARY, 0, is_nothing(&child, close));
  uint32_t skip = EMIT(&child, BRANCH, present, 0);
  iterator_step(&child, n, iterator, close);
  output(&child)->code[skip].args[1] = output(&child)->length;
  finish(&child);
  return close_child(f, &child, n);
}

static void for_of_iterator(Function *f, Node *n, uint32_t iterator, Symbol *sync) {
  Symbol *iter = source_alloc(&f->frontend->arena, sizeof *iter);
  Symbol *active = source_alloc(&f->frontend->arena, sizeof *active);
  EMIT(f, LOCAL_NEW, local(f, iter), iterator);
  EMIT(f, LOCAL_NEW, local(f, active), TEMP(f, BOOLEAN, 0));
  uint32_t body = iterator_loop(f, n, iter, active, sync);
  uint32_t catcher = pending_exception(f, n);
  uint32_t result = TEMP(f, TRY, body, catcher, undefined(f));
  uint32_t tag = TEMP(f, GET, result, number(f, 0));
  uint32_t value = TEMP(f, GET, result, number(f, 1));
  uint32_t skip = EMIT(f, BRANCH, read_symbol(f, active, n), 0);
  uint32_t close = iterator_close(f, n, iter);
  /* Preserve the original throw if return or its getter throws too. For
   * other completions any close error supersedes the pending transfer. */
  uint32_t throwing = TEMP(f, ARITH, binary_id("==="), tag, number(f, 1));
  uint32_t normal = EMIT(f, BRANCH, throwing, 0);
  TEMP(f, TRY, close, catcher, undefined(f));
  EMIT(f, THROW, value);
  output(f)->code[normal].args[1] = output(f)->length;
  TEMP(f, CALL, close);
  output(f)->code[skip].args[1] = output(f)->length;
  try_dispatch(f, tag, value);
}

/* Instructions carry the line of the innermost expression that they come from. */
static uint32_t expression(Function *f, Node *n) {
  uint32_t line = f->code.line;
  code_at(f, n);
  uint32_t value = expression_at(f, n);
  f->code.line = line;
  return value;
}

static void statement(Function *f, Node *n, int global) {
  if (!n) {
    return;
  }
  code_at(f, n);
  switch (n->kind) {
  case N_BLOCK:
    if (n->text) {
      Loop label = {.parent = f->loop,
                    .label = n->text,
                    .tries = f->tries,
                    .is_switch = 1,
                    .label_only = 1};
      f->loop = &label;
      block(f, n, 0);
      patch_loop(f, &label, 0);
    } else {
      block(f, n, 0);
    }
    return;
  case N_VARIABLES:
    if (n->flags & F_AMBIENT) {
      return;
    }
    for (Node *b = n->items; b; b = b->next) {
      if ((n->flags & F_VAR) && !b->b) {
        continue;
      }
      uint32_t first = output(f)->length;
      uint32_t value = named_value(f, b->b, binding_name(b->a));
      if (b->a->kind == N_NAME && b->a->text &&
          !strcmp(b->a->text, "[[import.meta]]")) {
        module_metadata(f, b->a, value);
      }
      BindMode mode = global || (n->flags & F_VAR) ? BIND_EXISTING : BIND_LOCAL;
      int guarded = f->module->script || f->module->cycle ||
                    (f->module->reads_early &&
                     (b->a->kind != N_NAME || symbol_guard(b->a->symbol)));
      if (global && guarded && !(n->flags & F_VAR)) {
        mode = BIND_LEXICAL;
      }
      bind_pattern(f, b->a, value, mode);
      if (global && mode == BIND_EXISTING &&
          ((n->flags & F_CONST) || (b->b && class_function(b->b))) &&
          b->a->kind == N_NAME && pure_expression(b->b)) {
        unread_range(f, frontend_resolve(b->a->symbol), first);
      }
    }
    return;
  case N_EXPR: {
    uint32_t value = expression(f, n->a);
    if (n->flags & F_GENERATOR) {
      iterator_object(f, value);
    }
    if (n->flags & F_PRIVATE_RECEIVER) {
      uint32_t ensure = TEMP(f, BUILTIN, ZX_BUILTIN_PRIVATE_RECEIVER);
      TEMP(f, CALL, ensure, value);
    }
    return;
  }
  case N_RETURN: {
    if (f->entry && !f->tries && has_tail_call(f, n->a)) {
      tail_value(f, n->a);
      return;
    }
    uint32_t value = expression(f, n->a);
    if (f->generator) {
      value = generator_instance(f, n, value);
    }
    if (f->tries > 0) {
      value = protocol(f, 2, value);
    }
    EMIT(f, RETURN, value);
    return;
  }
  case N_THROW: {
    uint32_t value = expression(f, n->a);
    EMIT(f, THROW, value);
    return;
  }
  case N_TRY: {
    uint32_t result;
    if (n->d) {
      /* A finisher callback cannot leave the enclosing function. Run finally
       * there instead, after protecting both try and catch. */
      Node inner = *n;
      inner.d = inner.next = NULL;
      Node protected = {
          .kind = N_BLOCK, .source = n->source, .start = n->start, .items = &inner};
      uint32_t body = try_thunk(f, n->c ? &protected : n->a, "<try>", NULL);
      uint32_t catcher = pending_exception(f, n);
      result = TEMP(f, TRY, body, catcher, undefined(f));
      block(f, n->d, 0);
    } else {
      uint32_t body = try_thunk(f, n->a, "<try>", NULL),
               catcher = n->c ? try_thunk(f, n->c, "<catch>", n->b) : undefined(f);
      result = TEMP(f, TRY, body, catcher, undefined(f));
    }
    uint32_t tag = TEMP(f, GET, result, number(f, 0)),
             value = TEMP(f, GET, result, number(f, 1));
    try_dispatch(f, tag, value);
    return;
  }
  case N_IF: {
    uint32_t test = expression(f, n->a), skip = EMIT(f, BRANCH, test, 0);
    statement(f, n->b, 0);
    if (n->c) {
      uint32_t done = EMIT(f, JUMP, 0);
      output(f)->code[skip].args[1] = output(f)->length;
      statement(f, n->c, 0);
      output(f)->code[done].args[0] = output(f)->length;
    } else {
      output(f)->code[skip].args[1] = output(f)->length;
    }
    return;
  }
  case N_SWITCH: {
    uint32_t subject = expression(f, n->a);
    Loop scope = {
        .parent = f->loop, .label = n->text, .tries = f->tries, .is_switch = 1};
    f->loop = &scope;
    block_declarations(f, n->b, 0);
    /* Evaluate tests only until the first match, even if default appears
     * earlier. Emit bodies in source order so falling through skips tests. */
    Words matches = {0};
    for (Node *item = n->b->items; item; item = item->next) {
      if (item->kind == N_CASE && item->a) {
        uint32_t test = expression(f, item->a);
        uint32_t different = TEMP(f, ARITH, 7, subject, test);
        push(&matches, EMIT(f, BRANCH, different, 0));
      }
    }
    /* The generated switch has dense state numbers in construction order,
     * which can differ from the numeric order of the cases. */
    GeneratorDispatch dispatch = {0};
    if (n->flags & F_GENERATOR) {
      scope.dispatch = &dispatch;
      dispatch.labels = resize(NULL, matches.count, sizeof *dispatch.labels);
    }
    uint32_t unmatched = EMIT(f, JUMP, 0);
    size_t label = 0;
    int has_default = 0;
    for (Node *item = n->b->items; item; item = item->next) {
      if (item->kind == N_CASE) {
        if (item->a) {
          output(f)->code[matches.data[label++]].args[1] = output(f)->length;
          if (scope.dispatch) {
            uint32_t state = (uint32_t)item->a->number;
            if (state >= matches.count) {
              source_error(n->source, n->start, "invalid generator state label");
            }
            dispatch.labels[state] = output(f)->length;
          }
        } else {
          output(f)->code[unmatched].args[0] = output(f)->length;
          has_default = 1;
        }
      } else if (item->kind != N_FUNCTION) {
        statement(f, item, 0);
      }
    }
    if (!has_default) {
      output(f)->code[unmatched].args[0] = output(f)->length;
    }
    for (size_t i = 0; i < dispatch.jumps.count; i++) {
      uint32_t *target = output(f)->code[dispatch.jumps.data[i]].args;
      if (*target >= matches.count) {
        source_error(n->source, n->start, "invalid generator state target");
      }
      *target = dispatch.labels[*target];
    }
    free(dispatch.labels);
    free(dispatch.jumps.data);
    free(matches.data);
    patch_loop(f, &scope, output(f)->length);
    return;
  }
  case N_FOR_OF:
  case N_FOR_IN: {
    Loop loop = {.parent = f->loop, .label = n->text, .tries = f->tries};
    f->loop = &loop;
    Node *pattern = n->a->items->a;
    /* A closure in the iterable expression keeps the uninitialized head
     * binding, separate from every iteration's initialized binding. */
    if (frontend_javascript(f->module) && !(n->a->flags & F_VAR)) {
      allocate_pattern(f, pattern, 0);
    }
    double shape = 0;
    uint32_t text = 0;
    uint32_t rows = n->kind == N_FOR_OF && !(n->flags & F_ASYNC)
                        ? matched_rows(f, n->b, &shape, &text)
                        : 0;
    uint32_t collection = rows ? rows : expression(f, n->b);
    uint32_t next_key = 0;
    if (n->kind == N_FOR_IN) {
      uint32_t keys = TEMP(f, BUILTIN, ZX_BUILTIN_FOR_IN_KEYS);
      collection = TEMP(f, CALL, keys, collection, TEMP(f, BOOLEAN, 1));
      next_key = TEMP(f, GET, collection, string(f, "next"));
    } else if (!rows) {
      collection = list_value(f, collection);
    }
    Type *source = n->kind == N_FOR_OF && !rows
                       ? frontend_infer(f->frontend, n->scope, n->b)
                       : NULL;
    int kind = source ? frontend_kind(source) : ZX_ARRAY;
    if (kind != ZX_ARRAY && kind != ZX_STRING) {
      /* Pull lazily so changes made by the loop body affect the next step.
       * Only an early exit calls return(), never normal exhaustion. */
      /* Lowered generators already expose next and return as closures. Passing
       * them through Iterator.from would drop the explicit resume argument. */
      uint32_t iterator = collection;
      Symbol *sync = NULL;
      if ((n->flags & F_ASYNC) && source->name && !strcmp(source->name, "Generator")) {
        sync = source_alloc(&f->frontend->arena, sizeof *sync);
        EMIT(f, LOCAL_NEW, local(f, sync), TEMP(f, BOOLEAN, 1));
      } else if ((n->flags & F_ASYNC) &&
                 (!source->name || strcmp(source->name, "AsyncGenerator"))) {
        uint32_t method = TEMP(f, GET, collection, well_known(f, "asyncIterator"));
        uint32_t missing = is_nothing(f, method);
        sync = source_alloc(&f->frontend->arena, sizeof *sync);
        EMIT(f, LOCAL_NEW, local(f, sync), missing);
        uint32_t async = EMIT(f, BRANCH, missing, 0);
        uint32_t from = TEMP(f, BUILTIN, ZX_BUILTIN_ITERATOR_OPEN);
        iterator = TEMP(f, CALL, from, collection);
        uint32_t ready = EMIT(f, JUMP, 0);
        output(f)->code[async].args[1] = output(f)->length;
        EMIT(f, MOVE, iterator, iterator_call(f, collection, method, 0));
        output(f)->code[ready].args[0] = output(f)->length;
      } else if (!(n->flags & F_ASYNC) &&
                 (!source->name || strcmp(source->name, "Generator"))) {
        uint32_t from = TEMP(f, BUILTIN, ZX_BUILTIN_ITERATOR_OPEN);
        iterator = TEMP(f, CALL, from, collection);
      }
      f->loop = loop.parent;
      for_of_iterator(f, n, iterator, sync);
      return;
    }
    uint32_t index = number(f, 0), one = number(f, 1);
    uint32_t start = output(f)->length;
    uint32_t more, record = 0;
    if (n->kind == N_FOR_IN) {
      record = iterator_call(f, collection, next_key, 0);
      uint32_t done = TEMP(f, GET, record, string(f, "done"));
      more = TEMP(f, UNARY, 0, done);
    } else {
      /* Re-read the length each time, including after mutation in the body.
       * The key comes right before the read, which native code then loads
       * from an array directly. */
      uint32_t length = property_read(f, collection, string(f, "length"), 0);
      more = TEMP(f, ARITH, binary_id("<"), index, length);
    }
    uint32_t skip = EMIT(f, BRANCH, more, 0);
    uint32_t item = n->kind == N_FOR_IN ? TEMP(f, GET, record, string(f, "value"))
                                        : property_read(f, collection, index, 0);
    if (rows) {
      double count = regexp_groups(shape) + 1.0;
      complete_match(f, item, shape, text,
                     pattern->kind == N_NAME && pattern->symbol
                         ? match_reads(n->d, frontend_resolve(pattern->symbol), count)
                     : pattern->kind == N_ARRAY ? MATCH_LENGTH
                                                : MATCH_ANY);
    } else if (n->kind == N_FOR_OF && frontend_kind(n->b->type) == ZX_STRING) {
      /* A string iterator consumes a valid UTF-16 surrogate pair as one
       * value, but yields lone surrogates unchanged. */
      uint32_t code = frontend_name(f->frontend, "charCodeAt");
      uint32_t unit = TEMP(f, METHOD, collection, code, index);
      uint32_t lower = TEMP(f, ARITH, binary_id(">="), unit, number(f, 0xd800));
      uint32_t outside = EMIT(f, BRANCH, lower, 0);
      uint32_t upper = TEMP(f, ARITH, binary_id("<"), unit, number(f, 0xdc00));
      uint32_t not_high = EMIT(f, BRANCH, upper, 0);
      uint32_t next = TEMP(f, ARITH, 0, index, one);
      unit = TEMP(f, METHOD, collection, code, next);
      lower = TEMP(f, ARITH, binary_id(">="), unit, number(f, 0xdc00));
      uint32_t too_low = EMIT(f, BRANCH, lower, 0);
      upper = TEMP(f, ARITH, binary_id("<"), unit, number(f, 0xe000));
      uint32_t too_high = EMIT(f, BRANCH, upper, 0);
      uint32_t second = property_read(f, collection, next, 0);
      uint32_t pair = TEMP(f, ARITH, 0, item, second);
      EMIT(f, MOVE, item, pair);
      EMIT(f, MOVE, index, next);
      output(f)->code[outside].args[1] = output(f)->length;
      output(f)->code[not_high].args[1] = output(f)->length;
      output(f)->code[too_low].args[1] = output(f)->length;
      output(f)->code[too_high].args[1] = output(f)->length;
    }
    if (n->flags & F_ASYNC) {
      item = await_value(f, NULL, item);
    }
    if (!(n->a->flags & F_VAR)) {
      allocate_pattern(f, pattern, 0);
    }
    bind_pattern(f, pattern, item, (n->a->flags & F_VAR) ? BIND_EXISTING : BIND_LOCAL);
    statement(f, n->d, 0);
    uint32_t step = output(f)->length;
    uint32_t next = TEMP(f, ARITH, 0, index, one);
    EMIT(f, MOVE, index, next);
    EMIT(f, JUMP, start);
    output(f)->code[skip].args[1] = output(f)->length;
    patch_loop(f, &loop, step);
    return;
  }
  case N_DO:
  case N_WHILE:
  case N_FOR: {
    Loop loop = {.parent = f->loop, .label = n->text, .tries = f->tries};
    f->loop = &loop;
    if (n->kind == N_FOR && n->a) {
      if (n->a->kind == N_VARIABLES) {
        if (!(n->a->flags & F_VAR)) {
          for (Node *b = n->a->items; b; b = b->next) {
            allocate_pattern(f, b->a, 0);
          }
        }
        statement(f, n->a, 0);
        /* The first iteration gets a copy too. Closures created by the
         * initializer keep the original lexical bindings. */
        if (!(n->a->flags & (F_VAR | F_CONST))) {
          for (Node *b = n->a->items; b; b = b->next) {
            allocate_pattern(f, b->a, 1);
          }
        }
      } else {
        expression(f, n->a);
      }
    }
    uint32_t start = output(f)->length, skip = UINT32_MAX;
    Node *test = n->kind == N_FOR ? n->b : n->a;
    if (test && n->kind != N_DO) {
      uint32_t value = expression(f, test);
      skip = EMIT(f, BRANCH, value, 0);
    }
    statement(f, n->kind == N_FOR ? n->d : n->b, 0);
    uint32_t step = start;
    if (n->kind == N_DO) {
      step = output(f)->length;
      uint32_t value = expression(f, test);
      skip = EMIT(f, BRANCH, value, 0);
    } else if (n->kind == N_FOR) {
      step = output(f)->length;
      if (n->a && n->a->kind == N_VARIABLES && !(n->a->flags & F_VAR)) {
        for (Node *b = n->a->items; b; b = b->next) {
          allocate_pattern(f, b->a, 1);
        }
      }
      if (n->c) {
        expression(f, n->c);
      }
    }
    EMIT(f, JUMP, start);
    if (skip != UINT32_MAX) {
      output(f)->code[skip].args[1] = output(f)->length;
    }
    patch_loop(f, &loop, step);
    return;
  }
  case N_BREAK:
  case N_CONTINUE: {
    if (n->flags & F_GENERATOR) {
      Loop *scope = f->loop;
      while (scope && !scope->dispatch) {
        scope = scope->parent;
      }
      if (!scope || scope->tries != f->tries) {
        source_error(n->source, n->start, "invalid generator state transition");
      }
      push(&scope->dispatch->jumps, EMIT(f, JUMP, (uint32_t)n->number));
      return;
    }
    Loop *target = control_target(f, n->kind == N_BREAK, n->text);
    if (!target) {
      source_error(n->source, n->start, "no enclosing target for control statement");
    }
    transfer(f, target, n->kind == N_BREAK);
    return;
  }
  case N_EXPORT:
    if (n->flags & F_DEFAULT) {
      uint32_t value = named_value(f, n->a, "default");
      n->flags |= F_CONST;
      initialize_lexical(f, n->symbol, n, value);
    }
    return;
  case N_IMPORT:
    resource_import(f, n);
    return;
  case N_TYPE:
  case N_INTERFACE:
  case N_EMPTY:
    return;
  default:
    source_error(n->source, n->start, "unsupported statement in lowering");
  }
}

/* Cache the complete evaluation result. If a dependency throws, every later
 * importer must see the very same exception, including thrown null/undefined. */
static uint32_t module_evaluator(Frontend *frontend, SourceModule *module,
                                 uint32_t body) {
  Function catcher;
  start(&catcher, frontend, module, NULL, "<module error>", 0);
  catcher.locals = 1;
  ZxFunction *fn = output(&catcher);
  fn->arity = 1;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = TYPE_UNKNOWN;
  uint32_t error = TEMP(&catcher, LOCAL_GET, 0);
  uint32_t thrown = protocol(&catcher, 5, error);
  EMIT(&catcher, RETURN, thrown);
  finish(&catcher);

  Function eval;
  start(&eval, frontend, module, NULL, "<evaluate>", 0);
  uint32_t slot = frontend->runtime->program.modules[module->index].slots++;
  SourceModule *cycle = module->cycle;
  if (cycle) {
    uint32_t error = TEMP(&eval, GLOBAL_GET, cycle->index, cycle->failure_slot);
    uint32_t clear = EMIT(&eval, BRANCH, error, 0);
    uint32_t reason = TEMP(&eval, GET, error, number(&eval, 1));
    EMIT(&eval, THROW, reason);
    output(&eval)->code[clear].args[1] = output(&eval)->length;
  }
  uint32_t result = TEMP(&eval, GLOBAL_GET, module->index, slot);
  uint32_t first = EMIT(&eval, BRANCH, result, 0);
  uint32_t cached = EMIT(&eval, JUMP, 0);
  output(&eval)->code[first].args[1] = output(&eval)->length;
  if (cycle) {
    if (cycle->cycle_task && !module->sync_evaluation && module->deferred) {
      uint32_t slot = cycle->cycle_task - 1;
      uint32_t task = TEMP(&eval, GLOBAL_GET, cycle->index, slot);
      uint32_t start = EMIT(&eval, BRANCH, task, 0);
      uint32_t skip = EMIT(&eval, JUMP, 0);
      output(&eval)->code[start].args[1] = output(&eval)->length;
      uint32_t current = TEMP(&eval, BUILTIN, ZX_BUILTIN_TASK_AWAITABLE);
      EMIT(&eval, GLOBAL_SET, cycle->index, slot, TEMP(&eval, CALL, current));
      output(&eval)->code[skip].args[0] = output(&eval)->length;
    }
    // A back edge sees an in-progress evaluation and returns immediately.
    uint32_t running = protocol(&eval, 0, undefined(&eval));
    EMIT(&eval, GLOBAL_SET, module->index, slot, running);
  }
  uint32_t run = TEMP(&eval, CLOSURE, body);
  uint32_t fail = TEMP(&eval, CLOSURE, catcher.index);
  uint32_t outcome = TEMP(&eval, TRY, run, fail, undefined(&eval));
  if (module->evaluating_slot && module->sync_evaluation) {
    /* Clear on both success and exception. Later reads replay the outcome. */
    EMIT(&eval, GLOBAL_SET, module->index, module->evaluating_slot - 1,
         undefined(&eval));
  }
  EMIT(&eval, GLOBAL_SET, module->index, slot, outcome);
  EMIT(&eval, MOVE, result, outcome);
  output(&eval)->code[cached].args[0] = output(&eval)->length;
  uint32_t failed = TEMP(&eval, GET, result, number(&eval, 0));
  uint32_t success = EMIT(&eval, BRANCH, failed, 0);
  if (cycle) {
    EMIT(&eval, GLOBAL_SET, cycle->index, cycle->failure_slot, result);
  }
  uint32_t reason = TEMP(&eval, GET, result, number(&eval, 1));
  EMIT(&eval, THROW, reason);
  output(&eval)->code[success].args[1] = output(&eval)->length;
  finish(&eval);
  return eval.index;
}

// Scripts use ordinary ZX globals and closures. A module body runs on first
// evaluation, after its dependencies. Classic script tags run at each use.
/* Gives the promise in SLOT, of the one evaluation of MODULE that BODY starts. */
static uint32_t shared_job(Frontend *frontend, SourceModule *module, uint32_t body,
                           uint32_t slot) {
  Function start_job;
  start(&start_job, frontend, module, NULL, "<evaluate>", 0);
  uint32_t job = TEMP(&start_job, GLOBAL_GET, module->index, slot);
  uint32_t first = EMIT(&start_job, BRANCH, job, 0);
  EMIT(&start_job, RETURN, job);
  output(&start_job)->code[first].args[1] = output(&start_job)->length;
  uint32_t run = TEMP(&start_job, CLOSURE, body);
  EMIT(&start_job, RETURN, TEMP(&start_job, CALL, run));
  finish(&start_job);
  return start_job.index;
}

static void lower_script(Function *init, SourceModule *module) {
  Frontend *frontend = init->frontend;
  ZxModule *m = &frontend->runtime->program.modules[module->index];
  if (!module->classic) {
    block_declarations(init, module->tree, 1);
  }
  Function body;
  start(&body, frontend, module, NULL, "<script>", 0);
  int async = module->deferred && !module->sync_evaluation &&
              (frontend_javascript(module) || module->waits);
  uint32_t job = 0; /* The slot of the promise, plus one. */
  if (async && !module->cycle) {
    /* Publish this task before the first dependency or top-level await.
     * Concurrent imports share both the pending job and its eventual error. */
    output(&body)->result = ZX_RESULT_ASYNC;
    uint32_t slot = m->slots++;
    job = slot + 1;
    uint32_t current = TEMP(&body, BUILTIN, ZX_BUILTIN_TASK_AWAITABLE);
    EMIT(&body, GLOBAL_SET, module->index, slot, TEMP(&body, CALL, current));
  }
  /* An import() starts here. Reject before evaluating
   * even the first sibling of an unresolved dependency. */
  if (module->missing_request) {
    reject_missing_request(&body, module);
  }
  if (module->evaluating_slot) {
    EMIT(&body, GLOBAL_SET, module->index, module->evaluating_slot - 1,
         number(&body, 1));
  }
  /* What waits does not hold up the imports after it. */
  Words waiting = {0};
  for (ModuleImport *edge = module->imports; edge; edge = edge->next) {
    SourceModule *dep = edge->target;
    if ((!dep->script && !dep->deferred) || (edge->mixed && !dep->waits) ||
        (module->sync_evaluation && dep->has_tla)) {
      continue;
    }
    uint32_t completion = evaluate_module(&body, dep, module->cycle == dep->cycle);
    if (async && dep->waits) {
      push(&waiting, completion);
    } else if (async && !dep->sync_evaluation) {
      TEMP(&body, AWAIT, completion);
    }
  }
  for (size_t i = 0; i < waiting.count; i++) {
    TEMP(&body, AWAIT, waiting.data[i]);
  }
  free(waiting.data);
  if (module->classic) {
    block_declarations(&body, module->tree, 1);
  }
  block_statements(&body, module->tree, 1);
  if (module->evaluating_slot && !module->sync_evaluation) {
    EMIT(&body, GLOBAL_SET, module->index, module->evaluating_slot - 1,
         undefined(&body));
  }
  finish(&body);
  uint32_t evaluator =
      job ? shared_job(frontend, module, body.index, job - 1) : body.index;
  if (!module->classic && module->script_entry != SCRIPT_HANDLER &&
      (!async || module->cycle)) {
    evaluator = module_evaluator(frontend, module, body.index);
    if (async) {
      /* Cycles retain the back-edge guard and shared failure record. */
      frontend->runtime->program.functions[evaluator].result = ZX_RESULT_ASYNC;
    }
  }
  uint32_t closure = TEMP(init, CLOSURE, evaluator);
  EMIT(init, GLOBAL_SET, module->index, module->evaluator, closure);
  if (module->script_entry || module->linked_target) {
    m->exports = resize(m->exports, m->export_count + 1, sizeof *m->exports);
    m->exports[m->export_count++] =
        (ZxExport){frontend_name(frontend, "[[evaluate]]"), module->evaluator,
                   ZX_FUNCTION, UINT32_MAX};
  }
}

/* A direct call targets one emitted function by id. The callee must keep the
   same binding for the program's whole run, so the module tree is scanned
   once for writes to every binding before lowering. */
static void mark_written(Symbol *symbol) {
  if (symbol) {
    symbol->written = 1;
  }
}

/* Every name reachable inside a write target loses direct-call eligibility,
   including names a pattern reads on the way to its targets. */
static void mark_written_names(Node *node) {
  if (!node) {
    return;
  }
  if (node->kind == N_NAME) {
    mark_written(node->symbol);
    return;
  }
  mark_written_names(node->a);
  mark_written_names(node->b);
  mark_written_names(node->c);
  mark_written_names(node->d);
  for (Node *item = node->items; item; item = item->next) {
    mark_written_names(item);
  }
}

static unsigned mark_writes(Node *node) {
  if (!node) {
    return 0;
  }
  if (node->kind == N_BINARY && parse_assignment_operator(node->text)) {
    /* A member or index write rebinds no binding; only a bare name or a
       destructuring pattern on the left side can. */
    if (node->a && (node->a->kind == N_NAME || node->a->kind == N_ARRAY ||
                    node->a->kind == N_OBJECT)) {
      mark_written_names(node->a);
    }
  } else if ((node->kind == N_UNARY || node->kind == N_POSTFIX) &&
             (!strcmp(node->text, "++") || !strcmp(node->text, "--")) && node->a &&
             node->a->kind == N_NAME) {
    mark_written(node->a->symbol);
  } else if ((node->kind == N_FOR_OF || node->kind == N_FOR_IN) && node->a &&
             node->a->kind == N_VARIABLES && (node->a->flags & F_VAR) &&
             node->a->items) {
    /* An existing binding as the loop target is written every iteration. */
    mark_written_names(node->a->items->a);
  }
  /* With no inherited guard, only subtrees containing one of these tests
   * can introduce an exclusion in narrow_names. */
  unsigned tests = node->kind == N_IF || node->kind == N_WHILE ||
                   node->kind == N_CONDITIONAL ||
                   (node->kind == N_BINARY &&
                    (!strcmp(node->text, "&&") || !strcmp(node->text, "||")));
  /* The children of an element are a list. */
  for (Node *child = node->a; child; child = node->kind == N_JSX ? child->next : NULL) {
    tests |= mark_writes(child);
  }
  tests |= mark_writes(node->b);
  tests |= mark_writes(node->c);
  tests |= mark_writes(node->d);
  for (Node *item = node->items; item; item = item->next) {
    tests |= mark_writes(item);
  }
  node->has_tests = tests != 0;
  return tests;
}

/* The library may be linked after the module that starts it. Its initializer is
 * guarded, so running it here and again at its own place is safe. */
static void start_library(Function *f, SourceModule *library) {
  uint32_t init = f->frontend->runtime->program.modules[library->index].init;
  TEMP(f, CALL, TEMP(f, CLOSURE, init));
}

/* Tells structuredClone how to copy the objects of a class with a hidden state,
 * in a program that uses both. */
static void register_clone(Function *f, SourceModule *owner, const char *state,
                           const char *copier) {
  SourceModule *library = f->frontend->clone_library;
  if (!owner || !library) {
    return;
  }
  if (library->index > f->module->index) {
    start_library(f, library);
  }
  TEMP(f, CALL, library_export(f, library, "registerState"), string(f, state),
       library_export(f, owner, copier));
}

/* Lets the libraries of the module of F add what they have. In a new REALM they started
 * already, and what they give the runner for all realms stays as it is. */
static void install_libraries(Function *f, int realm) {
  Frontend *frontend = f->frontend;
  SourceModule *module = f->module;
  if (module->javascript_object_statics) {
    SourceModule *library = module->javascript_object_statics;
    start_late_library(f, module, library, realm);
    if (f->lua_library) {
      TEMP(f, CALL, library_export(f, library, "installObjectStatics"),
           lua_bridge(f, "foreign_view"));
    } else {
      install_library(f, library, "installObjectStatics");
    }
  }
  if (module->javascript_object) {
    static const char *const parts[] = {"installFromEntries",      "installSameValue",
                                        "installHasOwn",           "installAccessors",
                                        "installGroupBy",          "installDescriptors",
                                        "installDefineProperties", "installSeal",
                                        "installClosed",           "installNames"};
    for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
      if (module->required_libraries[LIBRARY_OBJECT] >> i & 1) {
        install_library(f, module->javascript_object, parts[i]);
      }
    }
  }
  if (module->javascript_json) {
    if (f->lua_library) {
      TEMP(f, CALL, library_export(f, module->javascript_json, "installJSON"),
           lua_bridge(f, "foreign_view"));
    } else {
      install_library(f, module->javascript_json, "installJSON");
    }
  }
  if (module->javascript_reflect) {
    install_library(f, module->javascript_reflect, "installReflect");
  }
  if (module->required_libraries[LIBRARY_PROXY] & PROXY_ALL) {
    install_library(f, module->javascript_proxy, "installProxy");
  }
  if (module->javascript_promise) {
    uint32_t prototype = TEMP(f, CALL, promise_export(f, "installPromise"));
    TEMP(f, CALL, TEMP(f, BUILTIN, ZX_BUILTIN_AWAITABLE_PARENT), prototype);
  }
  if (module->javascript_array_async) {
    TEMP(f, CALL, library_export(f, module->javascript_array_async, "installFromAsync"),
         promise_export(f, "adopt"));
  }
  if (module->javascript_iterator) {
    install_library(f, module->javascript_iterator, "installIterator");
  }
  for (int kind = 0; kind < SOURCE_METHOD_KINDS && !realm; kind++) {
    if (module->javascript_methods[kind]) {
      install_methods(f, kind, module->javascript_methods[kind]);
    }
  }
  if (module->javascript_collections) {
    install_library(f, module->javascript_collections, "installCollections");
  }
  if (module->javascript_tables && realm) {
    install_library(f, module->javascript_tables, "installTableFill");
  } else if (module->javascript_tables) {
    install_table_fill(f, module->javascript_tables);
  }
  if (module->javascript_disposable) {
    install_library(f, module->javascript_disposable, "installDisposable");
  }
  if (module->javascript_async_disposable) {
    TEMP(f, CALL,
         library_export(f, module->javascript_async_disposable,
                        "installAsyncDisposable"),
         promise_export(f, "adopt"));
  }
  if (module->javascript_locale) {
    install_library(f, module->javascript_locale, "installLocale");
  }
  if (module->javascript_intl) {
    install_library(f, module->javascript_intl, "installIntl");
  }
  if (module->javascript_regexp) {
    frontend->regexp = module->javascript_regexp;
    if (realm || installs_regexp(frontend, module)) {
      emit_regexp_installers(frontend, module, &f->code, f->index, &f->registers);
    }
    if (!realm) {
      install_pattern_methods(f, module->javascript_regexp);
    }
  }
  if (module->javascript_date) {
    install_library(f, module->javascript_date, "installDate");
  }
  if (module->javascript_clone) {
    TEMP(f, CALL, library_export(f, module->javascript_clone, "installClone"),
         frontend->website ? window_member(f, "structuredClone", 0) : undefined(f));
  }
  register_clone(f, module->javascript_date, "Date", "copyDate");
  register_clone(f, module->javascript_regexp, "RegExp", "copyRegExp");
  if (module->javascript_temporal) {
    TEMP(f, CALL, library_export(f, module->javascript_temporal, "installTemporal"),
         undefined(f));
  }
  if (module->javascript_date && module->javascript_date_locale) {
    TEMP(f, CALL, library_export(f, module->javascript_date, "connectLocale"),
         library_export(f, module->javascript_date_locale, "formatDate"));
  }
  if (module->javascript_date && module->javascript_temporal) {
    TEMP(f, CALL, library_export(f, module->javascript_date, "connectTemporal"),
         library_export(f, module->javascript_temporal, "instantFromMilliseconds"));
  }
  if (module->javascript_console && !realm) {
    SourceModule *library = module->javascript_console;
    start_late_library(f, module, library, realm);
    install_library(f, library, "installConsole");
    Symbol *attach = frontend_find(library->scope, "installConsoleMember", 0);
    if (!attach) {
      source_error(&module->source, 0, "Console adapter has no member installer");
    }
    uint32_t add = TEMP(f, GLOBAL_GET, library->index, attach->slot);
    for (int i = 0; i < CONSOLE_METHODS; i++) {
      if (!(module->console_members & (1u << i))) {
        continue;
      }
      const char *name = frontend_console_names[i];
      Symbol *member = frontend_find(library->scope, name, 0);
      if (!member) {
        source_error(&module->source, 0, "Console adapter has no '%s' export", name);
      }
      uint32_t value = TEMP(f, GLOBAL_GET, library->index, member->slot);
      TEMP(f, CALL, add, string(f, name), value);
    }
  }
  if (module->javascript_math) {
    SourceModule *library = module->javascript_math;
    start_late_library(f, module, library, realm);
    install_library(f, library, "installMath");
  }
}

/* Whether a library keeps what belongs to one realm. The makers of shared objects, the
 * operators, the methods of plain values and the console serve all. */
static int realm_library(Frontend *frontend, const SourceModule *library) {
  const char *directory = strstr(library->path, "/modules/javascript/");
  if (!library->c99 || library->index < 0 || !directory ||
      library == frontend->value_parents || library == frontend->operator_rules) {
    return 0;
  }
  for (SourceModule *user = frontend->modules; user; user = user->next) {
    for (int kind = 0; kind < SOURCE_METHOD_KINDS; kind++) {
      if (user->javascript_methods[kind] == library &&
          user->javascript_regexp != library) {
        return 0;
      }
    }
    if (user->javascript_console == library) {
      return 0;
    }
  }
  return 1;
}

/* What prepares a realm for the scripts of N: the functions that start its own copies
 * of the libraries, and one that installs them and runs the script that names what the
 * realm's global object has. */
static uint32_t realm_start(Function *f, Node *n, Symbol *global) {
  Function child;
  start(&child, f->frontend, f->module, f, "startRealm", n->start);
  child.isolated = 1;
  child.locals = 1;
  ZxFunction *fn = output(&child);
  fn->arity = 1;
  fn->parameters = resize(NULL, 1, 1);
  fn->parameters[0] = TYPE_UNKNOWN;
  install_libraries(&child, 1);
  if (global) {
    write_symbol(&child, global, TEMP(&child, LOCAL_GET, 0), n);
  }
  for (Node *body = n->items; body; body = body->next) {
    if (body->text == frontend_realm_names) {
      TEMP(&child, CALL, expression(&child, body->a), TEMP(&child, LOCAL_GET, 0));
    }
  }
  EMIT(&child, RETURN, undefined(&child));
  finish(&child);
  Words starts = {0};
  const ZxProgram *program = &f->frontend->runtime->program;
  for (uint32_t i = 0; i < program->module_count; i++) {
    for (SourceModule *m = f->frontend->modules; m; m = m->next) {
      if (m->index == (int)i && realm_library(f->frontend, m)) {
        push(&starts, TEMP(f, CLOSURE, program->modules[i].init));
      }
    }
  }
  push(&starts, close_child(f, &child, n));
  uint32_t result = temporary(f, ZX_OP_ARRAY, starts.data, starts.count);
  free(starts.data);
  return result;
}

/* createRealm exposes the global directly. Save it in the factory's own frame
 * during the same isolated library initialization used by ShadowRealm. */
static uint32_t realm_factory(Function *f, Node *n) {
  Function factory;
  start(&factory, f->frontend, f->module, f, "createRealm", n->start);
  Symbol *global =
      n->d ? n->d->symbol : source_alloc(&f->frontend->arena, sizeof *global);
  local(&factory, global);
  factory.realm = n->d ? global : NULL;
  uint32_t link = TEMP(&factory, BUILTIN, ZX_BUILTIN_PROTOTYPE);
  uint32_t ctor =
      TEMP(&factory, CALL, link, string(&factory, "ShadowRealmConstructor"));
  uint32_t args = temporary(&factory, ZX_OP_ARRAY, NULL, 0);
  uint32_t construct = TEMP(&factory, BUILTIN, ZX_BUILTIN_CONSTRUCT);
  uint32_t instance = TEMP(&factory, CALL, construct, ctor, args, ctor);
  uint32_t scripts = indirect_eval(&factory, n, 1);
  uint32_t starts = realm_start(&factory, n, global);
  TEMP(&factory, CALL, link, string(&factory, "ShadowRealm"), instance, scripts,
       starts);
  EMIT(&factory, RETURN, load_symbol(&factory, global, n));
  finish(&factory);
  return close_child(f, &factory, n);
}

/* The start of a program whose entry waits: an async body that runs the module and then
 * its main function, or gives its view. */
static void waiting_entry(Function *init, SourceModule *module) {
  Function body;
  start(&body, init->frontend, module, NULL, "<start>", 0);
  output(&body)->result = ZX_RESULT_ASYNC;
  uint32_t evaluate = TEMP(&body, GLOBAL_GET, module->index, module->evaluator);
  TEMP(&body, AWAIT, TEMP(&body, CALL, evaluate));
  const char *const names[] = {"main", "zx_view", "default"};
  uint32_t result = undefined(&body);
  for (unsigned i = 0; i < 3; i++) {
    Symbol *s = frontend_find(module->scope, names[i], 0);
    if (!s || s->scope != module->scope || !(s->declaration->flags & F_EXPORT)) {
      continue;
    }
    Type *t = frontend_symbol_type(init->frontend, s);
    int function = t && t->kind == ZX_FUNCTION;
    if (i == 2 &&
        (!t || (t->kind != TYPE_ELEMENT && (!function || t->arity || !t->result ||
                                            t->result->kind != TYPE_ELEMENT)))) {
      break; /* An ordinary default export. */
    }
    result = read_symbol(&body, s, module->tree);
    if (function) {
      result = TEMP(&body, CALL, result);
    }
    break;
  }
  EMIT(&body, RETURN, result);
  finish(&body);
  uint32_t slot = init->frontend->runtime->program.modules[module->index].slots++;
  EMIT(init, GLOBAL_SET, module->index, slot, TEMP(init, CLOSURE, body.index));
  module->start_slot = slot + 1;
}

/* Whether another program can take in the image. */
int frontend_library_entry(const Frontend *frontend) {
  if (frontend->package_entry) {
    return 1;
  }
  const Scope *scope = frontend->entry->scope;
  int exports = 0;
  for (const Symbol *s = scope ? scope->symbols : NULL; s; s = s->next) {
    if (s->declaration && s->declaration->flags & F_EXPORT) {
      if (!strcmp(s->name, "main") || !strcmp(s->name, "zx_view") ||
          !strcmp(s->name, "default")) {
        return 0;
      }
      exports = 1;
    }
  }
  return exports;
}

/* The methods of Atomics have a name and a length, and no enumeration shows them. */
static void name_atomic_methods(Function *f, uint32_t ns) {
  static const struct {
    const char *name;
    int length;
  } methods[] = {
      {"load", 2},       {"store", 3}, {"exchange", 3},  {"compareExchange", 4},
      {"add", 3},        {"sub", 3},   {"and", 3},       {"or", 3},
      {"xor", 3},        {"wait", 4},  {"waitAsync", 4}, {"notify", 3},
      {"isLockFree", 1}, {"pause", 0}};

  uint32_t define = TEMP(f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE);
  uint32_t value = frontend_name(f->frontend, "value");
  uint32_t configurable = frontend_name(f->frontend, "configurable");
  uint32_t yes = TEMP(f, BOOLEAN, 1), no = TEMP(f, BOOLEAN, 0);
  uint32_t hidden = TEMP(f, OBJECT, frontend_name(f->frontend, "enumerable"), no);
  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    uint32_t name = string(f, methods[i].name);
    uint32_t method = TEMP(f, GET, ns, name);
    TEMP(f, CALL, define, method, string(f, "length"),
         TEMP(f, OBJECT, value, number(f, methods[i].length), configurable, yes));
    TEMP(f, CALL, define, method, string(f, "name"),
         TEMP(f, OBJECT, value, name, configurable, yes));
    TEMP(f, CALL, define, ns, name, hidden);
  }
}

void frontend_lower(Frontend *frontend, SourceModule *module) {
  Function f;
  if (module->linked_target || module->script_entry || module->dynamic_target ||
      javascript_namespace_source(module->path)) {
    ZxProgram *program = &frontend->runtime->program;
    javascript_namespace_order(&program->modules[module->index], program->strings);
  }
  if (module->object_maker) {
    ZxModule *m = &frontend->runtime->program.modules[module->index];
    m->exports = resize(m->exports, m->export_count + 1, sizeof *m->exports);
    m->exports[m->export_count++] =
        (ZxExport){frontend_name(frontend, "[[object]]"), module->object_maker - 1,
                   ZX_FUNCTION, UINT32_MAX};
  }
  mark_module_writes(module);
  start(&f, frontend, module, NULL, "<init>", 0);
  frontend->runtime->program.modules[module->index].init = f.index;
  /* A sibling may read properties during startup before the first Lua
   * import. Schedule the shared C bridge once, before that code can run.
   * The C initializer is guarded, so normal loading keeps the same state. */
  if (f.lua_library && module->index < f.lua_library->index &&
      !frontend->lua_bridge_scheduled) {
    uint32_t init = frontend->runtime->program.modules[f.lua_library->index].init;
    TEMP(&f, CALL, TEMP(&f, CLOSURE, init));
    frontend->lua_bridge_scheduled = 1;
  }
  if (frontend->operator_rules && !frontend->operator_rules_scheduled &&
      ecmascript_operators(module)) {
    /* Images of libraries hold copies of the same files, which have to be alike. */
    if (frontend_library_entry(frontend)) {
      frontend->operator_rules_apart = 1;
    } else {
      start_late_library(&f, module, frontend->operator_rules, 0);
      install_library(&f, frontend->operator_rules, "installOperators");
    }
    frontend->operator_rules_scheduled = 1;
  }
  /* The shared namespace has one configurable, non-enumerable tag. Install it
   * once, so subsequent reads respect a program's redefinition or deletion. */
  if (module->needs_atomics_tag && !frontend->atomics_tag_scheduled) {
    uint32_t ns = TEMP(&f, CALL, TEMP(&f, BUILTIN, ZX_BUILTIN_ATOMICS));
    uint32_t desc =
        TEMP(&f, OBJECT, frontend_name(frontend, "value"), string(&f, "Atomics"),
             frontend_name(frontend, "configurable"), TEMP(&f, BOOLEAN, 1));
    TEMP(&f, CALL, TEMP(&f, BUILTIN, ZX_BUILTIN_OBJECT_DEFINE), ns,
         well_known(&f, "toStringTag"), desc);
    name_atomic_methods(&f, ns);
    frontend->atomics_tag_scheduled = 1;
  }
  ask_prototype(&f, PROTOTYPE_OBJECT, "Object");
  ask_prototype(&f, PROTOTYPE_FUNCTION, "Function");
  ask_prototype(&f, PROTOTYPE_WRAPPER, "Boolean");
  ask_prototype(&f, PROTOTYPE_SYMBOL, "Symbol");
  ask_prototype(&f, PROTOTYPE_BIG, "BigInt");
  module->libraries_first = output(&f)->length;
  install_libraries(&f, 0);
  module->libraries_end = output(&f)->length;
  Scope *globals = module->scope->parent;
  if (globals && globals->owner == module->tree) {
    for (Symbol *s = globals->symbols; s; s = s->next) {
      Node *decl = s->declaration;
      if (decl->kind == N_BIND && decl->b && decl->b->scope == frontend->builtins) {
        write_symbol(&f, s,
                     s->name == frontend_script_holder ? host_scope(&f)
                                                       : expression(&f, decl->b),
                     decl);
      } else if (decl->kind == N_GET &&
                 (decl->flags & (F_GENERATOR | F_ASYNC | F_CONSTRUCT))) {
        write_symbol(&f, s, compiled_constructor(&f, decl), decl);
      }
    }
  }
  if (module->language_values) {
    give_language_values(&f, module->language_values);
  }
  give_module_objects(&f, module);
  if (module->script || module->deferred) {
    lower_script(&f, module);
    if (module == frontend->entry && module->deferred) {
      if (module->waits) {
        waiting_entry(&f, module);
      } else {
        uint32_t evaluate = TEMP(&f, GLOBAL_GET, module->index, module->evaluator);
        TEMP(&f, CALL, evaluate);
      }
    }
  } else if (module->cycle) {
    // Standalone ZX executes initializers in image order. Instantiate every
    // function in the component before the first member's top-level code.
    if (module->cycle == module) {
      for (SourceModule *m = frontend->modules; m; m = m->next) {
        if (m->cycle == module) {
          f.module = m;
          block_declarations(&f, m->tree, 1);
        }
      }
      f.module = module;
    }
    block_statements(&f, module->tree, 1);
  } else {
    block(&f, module->tree, 1);
  }
  finish(&f);
}
