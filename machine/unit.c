/* Makes, checks and prints the units of unit.h. */
#include "unit.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *format, ...);

/* Room for COUNT more elements of SIZE bytes in the list at LIST. */
static void room(void *list, size_t used, size_t count, size_t *capacity, size_t size) {
  if (used + count <= *capacity) {
    return;
  }
  size_t next = *capacity ? *capacity : 8;
  while (next < used + count) {
    next *= 2;
  }
  void *old, *grown;
  memcpy(&old, list, sizeof old);
  grown = realloc(old, next * size);
  if (!grown) {
    zx_error("out of memory");
  }
  memcpy(list, &grown, sizeof grown);
  *capacity = next;
}

#define ROOM(list, used, count, capacity)                                              \
  room(&(list), used, count, &(capacity), sizeof *(list))

uint32_t machine_symbol(MachineUnit *u, MachineSymbol symbol) {
  ROOM(u->symbols, u->symbol_count, 1, u->symbol_capacity);
  u->symbols[u->symbol_count] = symbol;
  return (uint32_t)u->symbol_count++;
}

uint32_t machine_address(MachineUnit *u, MachineAddress address) {
  ROOM(u->addresses, u->address_count, 1, u->address_capacity);
  u->addresses[u->address_count] = address;
  return (uint32_t)u->address_count++;
}

uint32_t machine_number_symbol(MachineUnit *u, size_t size, uint64_t value) {
  unsigned char bytes[16];
  for (size_t k = 0; k < sizeof bytes; k++) {
    bytes[k] = (unsigned char)(value >> 8 * (k % 8));
  }
  for (size_t k = 0; k < u->number_count; k++) {
    const MachineNumber *n = u->numbers + k;
    if (n->size == size && !memcmp(n->bytes, bytes, size)) {
      return n->symbol;
    }
  }
  unsigned char *kept = malloc(sizeof bytes);
  if (!kept) {
    zx_error("out of memory");
  }
  memcpy(kept, bytes, sizeof bytes);
  uint32_t symbol = machine_symbol(u, (MachineSymbol){.binding = MB_LOCAL,
                                                      .place = MD_CONST,
                                                      .alignment = (uint32_t)size,
                                                      .size = size,
                                                      .bytes = kept});
  ROOM(u->numbers, u->number_count, 1, u->number_capacity);
  u->numbers[u->number_count++] = (MachineNumber){kept, size, symbol};
  return symbol;
}

MachineFunction *machine_function(MachineUnit *u, uint32_t symbol) {
  MachineFunction *f = calloc(1, sizeof *f);
  if (!f) {
    zx_error("out of memory");
  }
  ROOM(u->functions, u->function_count, 1, u->function_capacity);
  u->symbols[symbol].place = MD_CODE;
  u->symbols[symbol].is_function = 1;
  u->symbols[symbol].function = (uint32_t)u->function_count;
  u->functions[u->function_count++] = f;
  f->symbol = symbol;
  return f;
}

uint32_t machine_register(MachineFunction *f, unsigned type) {
  ROOM(f->types, f->register_count, 1, f->type_capacity);
  f->types[f->register_count] = (unsigned char)type;
  return f->register_count++;
}

uint32_t machine_object(MachineFunction *f, uint64_t size, uint32_t alignment) {
  ROOM(f->objects, f->object_count, 1, f->object_capacity);
  f->objects[f->object_count] =
      (MachineObject){.size = size, .alignment = alignment ? alignment : 1};
  return (uint32_t)f->object_count++;
}

uint32_t machine_label(MachineFunction *f) {
  ROOM(f->labels, f->label_count, 1, f->label_capacity);
  f->labels[f->label_count] = MACHINE_NONE;
  return (uint32_t)f->label_count++;
}

void machine_place(MachineFunction *f, uint32_t label) {
  f->labels[label] = (uint32_t)f->count;
}

MachineOp *machine_op(MachineFunction *f, unsigned op, unsigned type, uint32_t to,
                      uint32_t a, uint32_t b) {
  ROOM(f->code, f->count, 1, f->capacity);
  MachineOp *made = f->code + f->count++;
  *made = (MachineOp){.op = (unsigned char)op,
                      .type = (unsigned char)type,
                      .line = f->line,
                      .to = to,
                      .a = a,
                      .b = b,
                      .c = MACHINE_NONE};
  return made;
}

uint32_t machine_call(MachineFunction *f, MachineCall call,
                      const MachineValue *arguments) {
  ROOM(f->arguments, f->argument_count, call.count, f->argument_capacity);
  call.arguments = (uint32_t)f->argument_count;
  if (call.count) {
    memcpy(f->arguments + f->argument_count, arguments, call.count * sizeof *arguments);
  }
  f->argument_count += call.count;
  ROOM(f->calls, f->call_count, 1, f->call_capacity);
  f->calls[f->call_count] = call;
  return (uint32_t)f->call_count++;
}

uint32_t machine_switch(MachineFunction *f, uint32_t other, const MachineCase *cases,
                        size_t count) {
  ROOM(f->cases, f->case_count, count, f->case_capacity);
  ROOM(f->switches, f->switch_count, 1, f->switch_capacity);
  f->switches[f->switch_count] =
      (MachineSwitch){(uint32_t)f->case_count, (uint32_t)count, other};
  if (count) {
    memcpy(f->cases + f->case_count, cases, count * sizeof *cases);
  }
  f->case_count += count;
  return (uint32_t)f->switch_count++;
}

void machine_free(MachineUnit *u) {
  if (!u) {
    return;
  }
  for (size_t i = 0; i < u->function_count; i++) {
    MachineFunction *f = u->functions[i];
    free(f->parameters);
    free(f->types);
    free(f->objects);
    free(f->code);
    free(f->labels);
    free(f->calls);
    free(f->arguments);
    free(f->switches);
    free(f->cases);
    free(f);
  }
  for (size_t k = 0; k < u->number_count; k++) {
    free(u->numbers[k].bytes);
  }
  free(u->numbers);
  free(u->functions);
  free(u->symbols);
  free(u->addresses);
  free(u);
}

/* ---------- what each operation takes ---------- */

/* Which of a, b and c are registers, and whether there is a result. Capitals name the
 * type: T that of the operation, I an i32, L an i64, W an i32 or i64, R that of the
 * result, and - is no register. The first is for `to`. */
static const char *const shapes[MO_OPERATIONS] = {[MO_NOTHING] = "----",
                                                  [MO_CONST] = "T---",
                                                  [MO_COPY] = "TT--",
                                                  [MO_ADD] = "TTT-",
                                                  [MO_SUB] = "TTT-",
                                                  [MO_MUL] = "TTT-",
                                                  [MO_DIV] = "TTT-",
                                                  [MO_UDIV] = "TTT-",
                                                  [MO_REM] = "TTT-",
                                                  [MO_UREM] = "TTT-",
                                                  [MO_AND] = "TTT-",
                                                  [MO_OR] = "TTT-",
                                                  [MO_XOR] = "TTT-",
                                                  [MO_SHL] = "TTI-",
                                                  [MO_SHR] = "TTI-",
                                                  [MO_SAR] = "TTI-",
                                                  [MO_ROTL] = "TTI-",
                                                  [MO_NEG] = "TT--",
                                                  [MO_NOT] = "TT--",
                                                  [MO_COMPARE] = "ITT-",
                                                  [MO_CONVERT] = "RT--",
                                                  [MO_SELECT] = "TITT",
                                                  [MO_SQRT] = "TT--",
                                                  [MO_ABS] = "TT--",
                                                  [MO_COPYSIGN] = "TTT-",
                                                  [MO_CLZ] = "IT--",
                                                  [MO_CTZ] = "IT--",
                                                  [MO_POPCOUNT] = "IT--",
                                                  [MO_BSWAP] = "TT--",
                                                  [MO_HIGH] = "TTT-",
                                                  [MO_UHIGH] = "TTT-",
                                                  [MO_OVERFLOW] = "TTTI",
                                                  [MO_SYMBOL] = "L---",
                                                  [MO_STACK] = "L---",
                                                  [MO_LOAD] = "TL--",
                                                  [MO_STORE] = "-LT-",
                                                  [MO_MOVE] = "-LL-",
                                                  [MO_FILL] = "-L--",
                                                  [MO_ATOMIC] = "oLoo",
                                                  [MO_FENCE] = "----",
                                                  [MO_PAUSE] = "----",
                                                  [MO_FRAME_ADDRESS] = "L---",
                                                  [MO_JUMP] = "----",
                                                  [MO_BRANCH] = "-W--",
                                                  [MO_SWITCH] = "-W--",
                                                  [MO_CALL] = "o---",
                                                  [MO_CALL_VALUE] = "oL--",
                                                  [MO_RETURN] = "-oo-",
                                                  [MO_UNREACHABLE] = "----",
                                                  [MO_TRAP] = "----",
                                                  [MO_VA_START] = "-L--",
                                                  [MO_SWITCH_STACK] = "-LL-",
                                                  [MO_SAVED_REGISTERS] = "-L--",
                                                  [MO_ALLOCATE] = "LLo-",
                                                  [MO_VECTOR] = "oooo",
                                                  [MO_SECOND] = "T---"};

static const char *const names[MO_OPERATIONS] = {"nothing",
                                                 "const",
                                                 "copy",
                                                 "add",
                                                 "sub",
                                                 "mul",
                                                 "div",
                                                 "udiv",
                                                 "rem",
                                                 "urem",
                                                 "and",
                                                 "or",
                                                 "xor",
                                                 "shl",
                                                 "shr",
                                                 "sar",
                                                 "rotl",
                                                 "neg",
                                                 "not",
                                                 "compare",
                                                 "convert",
                                                 "select",
                                                 "sqrt",
                                                 "abs",
                                                 "copysign",
                                                 "clz",
                                                 "ctz",
                                                 "popcount",
                                                 "bswap",
                                                 "high",
                                                 "uhigh",
                                                 "overflow",
                                                 "symbol",
                                                 "stack",
                                                 "load",
                                                 "store",
                                                 "move",
                                                 "fill",
                                                 "atomic",
                                                 "fence",
                                                 "pause",
                                                 "frame",
                                                 "jump",
                                                 "branch",
                                                 "switch",
                                                 "call",
                                                 "call.value",
                                                 "return",
                                                 "unreachable",
                                                 "trap",
                                                 "va.start",
                                                 "switch.stack",
                                                 "saved.registers",
                                                 "allocate",
                                                 "vector",
                                                 "second"};

/* What an operation gets as operand K: 0 no register, else a set of types. */
static unsigned expected(const MachineOp *op, int k) {
  switch (shapes[op->op][k]) {
  case 'T':
    return 1u << op->type;
  case 'I':
    return 1u << MT_I32;
  case 'L':
    return 1u << MT_I64;
  case 'W':
    return 1u << MT_I32 | 1u << MT_I64;
  case 'R':
    return 1u << op->result;
  case 'o':
    return ~0u; /* checked elsewhere, may be MACHINE_NONE */
  default:
    return 0;
  }
}

static const char *problem(const char *format, ...) {
  static char text[256];
  va_list list;
  va_start(list, format);
  vsnprintf(text, sizeof text, format, list);
  va_end(list);
  return text;
}

static const char *check_value(const MachineFunction *f, const MachineValue *v) {
  if (v->reg >= f->register_count) {
    return "a call without a register for a value";
  }
  unsigned type = v->type ? v->type : MT_I64;
  if (f->types[v->reg] != type) {
    return "a call with a value of another type";
  }
  if (!v->type && (v->halves[0] == MP_NONE || !v->size)) {
    return "a call with a struct without a class";
  }
  return NULL;
}

static const char *check_operation(const MachineUnit *u, const MachineFunction *f,
                                   const MachineOp *op) {
  uint32_t registers[4] = {op->to, op->a, op->b, op->c};
  if (op->op >= MO_OPERATIONS || op->type >= MT_TYPES) {
    return "an unknown operation";
  }
  for (int k = 0; k < 4; k++) {
    unsigned types = expected(op, k);
    if (!types || (types == ~0u && registers[k] == MACHINE_NONE)) {
      continue;
    }
    if (registers[k] >= f->register_count) {
      return "a register that does not exist";
    }
    if (!(types >> f->types[registers[k]] & 1)) {
      return "a register of another type";
    }
  }
  switch (op->op) {
  case MO_SYMBOL:
  case MO_CALL:
    if (op->a >= u->symbol_count) {
      return "a symbol that does not exist";
    }
    break;
  case MO_STACK:
    if (op->a >= f->object_count) {
      return "a stack object that does not exist";
    }
    break;
  case MO_JUMP:
    if (op->a >= f->label_count) {
      return "a label that does not exist";
    }
    break;
  case MO_BRANCH:
    if (op->b >= f->label_count || op->c >= f->label_count) {
      return "a label that does not exist";
    }
    break;
  case MO_SWITCH:
    if (op->b >= f->switch_count || f->switches[op->b].other >= f->label_count) {
      return "a switch that does not exist";
    }
    break;
  case MO_LOAD: {
    static const unsigned char types[ML_KINDS] = {
        MT_I32, MT_I32, MT_I32, MT_I32, MT_I32, MT_I64, MT_F32, MT_F64, MT_V128};
    if (op->kind >= ML_KINDS || op->type != types[op->kind]) {
      return "a load of another type";
    }
    break;
  }
  case MO_STORE: {
    static const unsigned char types[MS_KINDS] = {MT_I32, MT_I32, MT_I32, MT_I64,
                                                  MT_F32, MT_F64, MT_V128};
    if (op->kind >= MS_KINDS || op->type != types[op->kind]) {
      return "a store of another type";
    }
    break;
  }
  default:
    break;
  }
  if (op->op == MO_CALL || op->op == MO_CALL_VALUE) {
    if (op->b >= f->call_count) {
      return "a call without its record";
    }
    const MachineCall *call = f->calls + op->b;
    for (uint32_t k = 0; k < call->count; k++) {
      const char *wrong = check_value(f, f->arguments + call->arguments + k);
      if (wrong) {
        return wrong;
      }
    }
    if (call->result.type && op->to != MACHINE_NONE &&
        f->types[op->to] != call->result.type) {
      return "a call with a result of another type";
    }
    if (!call->result.type && call->result.size) {
      return check_value(f, &call->result);
    }
  }
  return NULL;
}

/* Whether the code after an operation can only be reached by a label. */
static int ends(const MachineFunction *f, const MachineOp *op) {
  return op->op == MO_JUMP || op->op == MO_BRANCH || op->op == MO_SWITCH ||
         op->op == MO_RETURN || op->op == MO_UNREACHABLE || op->op == MO_TRAP ||
         op->op == MO_SWITCH_STACK ||
         ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].never);
}

const char *machine_check(const MachineUnit *u) {
  for (size_t i = 0; i < u->function_count; i++) {
    const MachineFunction *f = u->functions[i];
    const char *name = u->symbols[f->symbol].name, *wrong = NULL;
    size_t at = 0;
    if (f->parameter_count > f->register_count) {
      wrong = "fewer registers than parameters";
    }
    for (size_t k = 0; k < f->label_count && !wrong; k++) {
      if (f->labels[k] != MACHINE_NONE && f->labels[k] >= f->count) {
        wrong = "a label behind the end";
      }
    }
    for (; at < f->count && !wrong; at++) {
      wrong = check_operation(u, f, f->code + at);
    }
    if (!wrong && (!f->count || !ends(f, f->code + f->count - 1))) {
      wrong = "the end is open";
    }
    if (wrong) {
      return problem("%s, operation %zu: %s", name ? name : "?", at ? at - 1 : 0,
                     wrong);
    }
  }
  return NULL;
}

/* ---------- text ---------- */

static const char type_names[MT_TYPES][5] = {"void", "i32", "i64",
                                             "f32",  "f64", "v128"};

static void print_value(FILE *out, const MachineValue *v, int with_register) {
  if (v->type) {
    fprintf(out, " %s", type_names[v->type]);
  } else if (v->size) {
    fprintf(out, " struct(%u,%u,%u%u)", v->size, v->alignment, v->halves[0],
            v->halves[1]);
  } else {
    fprintf(out, " void");
    return;
  }
  if (with_register) {
    fprintf(out, " %%%u", v->reg);
  }
}

static void print_function(FILE *out, const MachineUnit *u, const MachineFunction *f) {
  fprintf(out, "function %s%s%s%s", u->symbols[f->symbol].name,
          f->variadic ? " variadic" : "", f->is_inline ? " inline" : "",
          f->never_returns ? " never" : "");
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    print_value(out, f->parameters + k, 0);
  }
  fprintf(out, " ->");
  print_value(out, &f->result, 0);
  fprintf(out, "\n");
  for (size_t k = 0; k < f->object_count; k++) {
    fprintf(out, "  object %zu: %llu bytes, alignment %u%s\n", k,
            (unsigned long long)f->objects[k].size, f->objects[k].alignment,
            f->objects[k].kept ? ", kept" : "");
  }
  uint32_t line = 0;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    for (size_t k = 0; k < f->label_count; k++) {
      if (f->labels[k] == i) {
        fprintf(out, " L%zu:\n", k);
      }
    }
    if (op->line != line) {
      line = op->line;
      fprintf(out, "  ; line %u\n", line);
    }
    fprintf(out, "  ");
    if (op->to != MACHINE_NONE) {
      fprintf(out, "%%%u = ", op->to);
    }
    fprintf(out, "%s", names[op->op]);
    if (op->type) {
      fprintf(out, ".%s", type_names[op->type]);
    }
    if (op->kind) {
      fprintf(out, " kind %u", op->kind);
    }
    if (op->size) {
      fprintf(out, " size %u", op->size);
    }
    if (op->is_volatile) {
      fprintf(out, " volatile");
    }
    uint32_t registers[4] = {op->to, op->a, op->b, op->c};
    for (int k = 1; k < 4; k++) {
      if (expected(op, k) && registers[k] != MACHINE_NONE) {
        fprintf(out, " %%%u", registers[k]);
      }
    }
    if (op->op == MO_SYMBOL || op->op == MO_CALL) {
      const char *name = u->symbols[op->a].name;
      name ? fprintf(out, " %s", name) : fprintf(out, " symbol%u", op->a);
    } else if (op->op == MO_STACK) {
      fprintf(out, " object%u", op->a);
    } else if (op->op == MO_JUMP) {
      fprintf(out, " L%u", op->a);
    } else if (op->op == MO_BRANCH) {
      fprintf(out, " L%u L%u", op->b, op->c);
    } else if (op->op == MO_SWITCH) {
      const MachineSwitch *s = f->switches + op->b;
      for (uint32_t k = 0; k < s->count; k++) {
        const MachineCase *c = f->cases + s->first + k;
        fprintf(out, " %lld:L%u", (long long)c->value, c->label);
      }
      fprintf(out, " else L%u", s->other);
    }
    if (op->op == MO_CALL || op->op == MO_CALL_VALUE) {
      const MachineCall *call = f->calls + op->b;
      fprintf(out, " (");
      for (uint32_t k = 0; k < call->count; k++) {
        fprintf(out, "%s", k && k == call->fixed && call->variadic ? " ..." : "");
        print_value(out, f->arguments + call->arguments + k, 1);
      }
      fprintf(out, " ) ->");
      print_value(out, &call->result, !call->result.type);
      fprintf(out, "%s%s", call->twice ? " twice" : "", call->never ? " never" : "");
    }
    if (op->value || op->op == MO_CONST) {
      fprintf(out, " %lld", (long long)op->value);
    }
    fprintf(out, "\n");
  }
}

void machine_print(const MachineUnit *u, void *file) {
  static const char *const bindings[] = {"local", "global", "weak"};
  static const char *const places[] = {"undefined", "code",     "const",   "data",
                                       "zero",      "tls.data", "tls.zero"};
  FILE *out = file;
  fprintf(out, "unit %s\n", u->file ? u->file : "");
  for (size_t i = 0; i < u->symbol_count; i++) {
    const MachineSymbol *s = u->symbols + i;
    fprintf(out, "symbol %zu %s %s %s, %llu bytes, alignment %u", i,
            s->name ? s->name : "-", bindings[s->binding], places[s->place],
            (unsigned long long)s->size, s->alignment);
    if (s->bytes && s->place != MD_CODE) {
      fprintf(out, ":");
      for (uint64_t k = 0; k < s->size && k < 64; k++) {
        fprintf(out, " %02x", s->bytes[k]);
      }
      if (s->size > 64) {
        fprintf(out, " ...");
      }
    }
    fprintf(out, "\n");
    for (uint32_t k = 0; k < s->address_count; k++) {
      const MachineAddress *a = u->addresses + s->first_address + k;
      fprintf(out, "  at %llu: symbol %u + %lld\n", (unsigned long long)a->offset,
              a->symbol, (long long)a->addend);
    }
  }
  for (size_t i = 0; i < u->function_count; i++) {
    print_function(out, u, u->functions[i]);
  }
}
