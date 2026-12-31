/* Builds functions into their callers, see inline.h.
 *
 * A function is finished before its callers copy it, so a chain of small functions
 * becomes one. The copy gets new registers, objects, labels, calls and switches. Its
 * parameters become copies of the arguments, and each return a copy of the result and a
 * jump behind the call. At the end, a call of strcmp gets a part of it in front. */
#include "inline.h"
#include "plan.h"
#include <stdlib.h>
#include <string.h>

_Noreturn void zx_error(const char *format, ...);

/* Sizes in operations. A call costs about as much as the first of them. */
enum {
  SMALL = 14,           /* in any place */
  MARKED = 40,          /* with `inline` */
  STRUCT_INLINE = 512,  /* marked, with a small struct argument and few calls */
  ONCE = 300,           /* with one call in the whole unit */
  FEW = 100,            /* all copies together of a local function that calls nothing */
  LARGE_CALLER = 12000, /* gets nothing more, except what is small or marked */
  LARGEST_CALLER = 40000,
  LARGE_FRAME = 256 /* bytes of stack objects that a caller does not want */
};

typedef struct {
  uint32_t calls;      /* places that call it by name */
  uint32_t other_uses; /* and those that take its address */
  uint32_t size;
  uint32_t work; /* the same without numbers and addresses, mostly parts of others */
  uint64_t frame;
  unsigned char
      state;          /* 0: untouched, 1: its callees are being finished, 2: finished */
  unsigned char fits; /* Nothing in it has to stay in a function of its own. */
  unsigned char reads_only;
  unsigned char calculates; /* It touches no memory and has no loop. */
} Facts;

typedef struct {
  MachineUnit *u;
  Facts *facts;
  int level;
} Inliner;

static void *zeroed(size_t count, size_t size) {
  void *memory = calloc(count ? count : 1, size);
  if (!memory) {
    zx_error("out of memory");
  }
  return memory;
}

/* The function that OP calls by name, if this unit defines it. */
static const MachineSymbol *called(const MachineUnit *u, const MachineOp *op) {
  const MachineSymbol *s = u->symbols + op->a;
  return op->op == MO_CALL && s->place == MD_CODE ? s : NULL;
}

/* ---------- what a function is like ---------- */

/* The library's root of a negative number, for errno. machine_signs often finds that
 * the number is none, and then the call goes away. */
static int is_root(const MachineUnit *u, const MachineOp *op) {
  const MachineSymbol *s = u->symbols + op->a;
  return op->op == MO_CALL && s->place == MD_UNDEFINED && s->name &&
         (!strcmp(s->name, "sqrtf") || !strcmp(s->name, "sqrt"));
}

static void measure(const MachineUnit *u, const MachineFunction *f, Facts *facts) {
  facts->size = facts->work = 0;
  facts->frame = 0;
  facts->fits = !f->variadic;
  facts->reads_only = facts->calculates = 1;
  for (size_t i = 0; i < f->object_count; i++) {
    facts->frame += f->objects[i].size;
  }
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    facts->size += op->op != MO_NOTHING;
    facts->work += op->op != MO_NOTHING && op->op != MO_CONST && op->op != MO_SYMBOL &&
                   op->op != MO_STACK;
    switch (op->op) {
    case MO_VA_START:
    case MO_FRAME_ADDRESS:
    case MO_SAVED_REGISTERS:
    case MO_SWITCH_STACK:
    case MO_ALLOCATE: /* In a loop of the caller, it would take more and more. */
      facts->fits = 0;
      break;
    case MO_CALL:
    case MO_CALL_VALUE:
      facts->fits = facts->fits && !f->calls[op->b].twice;
      facts->size += f->calls[op->b].count;
      facts->reads_only = 0;
      facts->calculates = facts->calculates && is_root(u, op);
      break;
    case MO_STORE:
    case MO_MOVE:
    case MO_FILL:
    case MO_ATOMIC:
    case MO_FENCE:
      facts->reads_only = facts->calculates = 0;
      break;
    case MO_LOAD:
    case MO_STACK:
    case MO_SWITCH:
      facts->calculates = 0;
      break;
    case MO_JUMP:
      facts->calculates = facts->calculates && f->labels[op->a] > i;
      break;
    case MO_BRANCH:
      facts->calculates =
          facts->calculates && f->labels[op->b] > i && f->labels[op->c] > i;
      break;
    default:
      break;
    }
  }
}

static int same_value(const MachineValue *a, const MachineValue *b) {
  return a->type == b->type && (a->type || a->size == b->size);
}

/* C allows a call with other types than those of the function, if it is never made. */
static int same_types(const MachineFunction *f, const MachineFunction *caller,
                      const MachineCall *call) {
  if (call->variadic || call->twice || call->count != f->parameter_count ||
      !same_value(&call->result, &f->result)) {
    return 0;
  }
  for (uint32_t k = 0; k < call->count; k++) {
    if (!same_value(caller->arguments + call->arguments + k, f->parameters + k)) {
      return 0;
    }
  }
  return 1;
}

static int wanted(const Inliner *in, const MachineFunction *caller, size_t caller_size,
                  const MachineOp *op, size_t index) {
  const MachineSymbol *s = called(in->u, op);
  if (!s || s->binding == MB_WEAK) {
    return 0;
  }
  const MachineFunction *f = in->u->functions[s->function];
  const Facts *facts = in->facts + s->function;
  const MachineCall *call = caller->calls + op->b;
  if (f == caller || facts->state != 2 || !facts->fits || f->never_inline ||
      !same_types(f, caller, call)) {
    return 0;
  }
  if (f->always_inline) {
    return 1;
  }
  if (in->level > 3) {
    return caller_size <= LARGE_CALLER;
  }
  if (!in->level || facts->frame > LARGE_FRAME) {
    return 0;
  }
  if (facts->size <= SMALL) {
    return 1;
  }
  if (f->cold || call->never || caller->cold ||
      caller_size > (f->is_inline ? LARGEST_CALLER : LARGE_CALLER)) {
    return 0;
  }
  if (s->binding == MB_LOCAL && facts->calls == 1 && !facts->other_uses) {
    return facts->size <= ONCE;
  }
  if (s->binding == MB_LOCAL && !facts->other_uses && !f->call_count &&
      facts->work <= 2 * SMALL && facts->calls * facts->work <= FEW) {
    return 1;
  }
  /* A constant size can eliminate tail loops from a short local helper. */
  if (s->binding == MB_LOCAL && facts->calls <= 8 && facts->size <= 128 &&
      !facts->other_uses && facts->frame <= 16 && call->count <= 4) {
    for (size_t i = 1; i <= index && i <= 6; i++) {
      const MachineOp *arg = op - i;
      if (arg->op == MO_CONST && arg->type == MT_I64) {
        for (uint32_t k = 0; k < call->count; k++) {
          if (caller->arguments[call->arguments + k].reg == arg->to) {
            return 1;
          }
        }
      }
    }
  }
  if (!f->is_inline) {
    return 0;
  }
  /* Leaf expressions often shrink after their arguments become known. */
  if (facts->size <= MARKED || (facts->reads_only && facts->size <= 2 * MARKED)) {
    return 1;
  }
  /* No float stays in a register across a call, so formulas cost the caller more. */
  if (facts->calculates && f->result.type >= MT_F32 && facts->size <= 4 * MARKED) {
    return 1;
  }
  /* Passing a small struct by value can force a spill and reload of every field. */
  if (facts->calls <= 8 && facts->size <= STRUCT_INLINE) {
    for (uint32_t k = 0; k < call->count; k++) {
      if (!f->parameters[k].type && f->parameters[k].size <= 16) {
        return 1;
      }
    }
  }
  return 0;
}

/* ---------- the copy ---------- */

static MachineOp *copy_register(MachineFunction *f, unsigned type, uint32_t to,
                                uint32_t from) {
  return machine_op(f, MO_COPY, type, to, from, MACHINE_NONE);
}

static void move_struct(MachineFunction *f, uint32_t to, uint32_t from,
                        const MachineValue *v) {
  MachineOp *op = machine_op(f, MO_MOVE, 0, MACHINE_NONE, to, from);
  op->value = v->size;
  while (op->kind < 4 && (2u << op->kind) <= v->alignment) {
    op->kind++;
  }
}

/* Whether F uses the address in parameter P only to read and write there. */
static int stays_inside(const MachineFunction *f, uint32_t p) {
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    int at_a = op->op == MO_LOAD || op->op == MO_STORE || op->op == MO_MOVE ||
               op->op == MO_FILL || op->op == MO_ATOMIC;
    int no_register_a = op->op == MO_SYMBOL || op->op == MO_STACK ||
                        op->op == MO_JUMP || op->op == MO_CALL;
    int no_register_b = op->op == MO_BRANCH || op->op == MO_SWITCH ||
                        op->op == MO_CALL || op->op == MO_CALL_VALUE;
    if (op->to == p || (op->a == p && !at_a && !no_register_a) ||
        (op->b == p && op->op != MO_MOVE && !no_register_b) ||
        (op->c == p && op->op != MO_BRANCH)) {
      return 0;
    }
  }
  for (size_t i = 0; i < f->argument_count; i++) {
    if (f->arguments[i].reg == p) {
      return 0;
    }
  }
  for (size_t i = 0; i < f->call_count; i++) {
    if (!f->calls[i].result.type && f->calls[i].result.size &&
        f->calls[i].result.reg == p) {
      return 0;
    }
  }
  return 1;
}

/* The register of the copy that holds the address of a struct argument. The function
 * may write to its struct, and others to the original, unless nothing here writes. */
static void copy_argument(MachineFunction *f, uint32_t parameter,
                          const MachineValue *argument, int reads_only, int stays) {
  if (argument->type || reads_only) {
    copy_register(f, argument->type ? argument->type : MT_I64, parameter,
                  argument->reg);
    return;
  }
  uint32_t object = machine_object(f, argument->size,
                                   argument->alignment > 8 ? argument->alignment : 8);
  f->objects[object].kept = (unsigned char)stays;
  machine_op(f, MO_STACK, MT_I64, parameter, object, MACHINE_NONE);
  move_struct(f, parameter, argument->reg, argument);
}

static uint32_t moved(uint32_t number, uint32_t by) {
  return number == MACHINE_NONE ? number : number + by;
}

/* Where the numbers of a copied function begin in its caller. */
typedef struct {
  uint32_t registers, objects, labels, calls, switches;
} Places;

static void copy_operation(MachineFunction *f, const MachineOp *from,
                           const Places *at) {
  MachineOp *op = machine_op(f, from->op, from->type, from->to, from->a, from->b);
  *op = *from;
  op->to = moved(op->to, at->registers);
  switch (op->op) {
  case MO_SYMBOL:
    break;
  case MO_STACK:
    op->a += at->objects;
    break;
  case MO_JUMP:
    op->a += at->labels;
    break;
  case MO_BRANCH:
    op->a += at->registers;
    op->b += at->labels;
    op->c += at->labels;
    break;
  case MO_SWITCH:
    op->a += at->registers;
    op->b += at->switches;
    break;
  case MO_CALL:
    op->b += at->calls;
    break;
  case MO_CALL_VALUE:
    op->a += at->registers;
    op->b += at->calls;
    break;
  default:
    op->a = moved(op->a, at->registers);
    op->b = moved(op->b, at->registers);
    op->c = moved(op->c, at->registers);
  }
}

/* The labels of the copy follow its operations. */
static void copy_lists(MachineFunction *f, const MachineFunction *from, Places *at) {
  *at = (Places){f->register_count, (uint32_t)f->object_count, (uint32_t)f->label_count,
                 (uint32_t)f->call_count, (uint32_t)f->switch_count};
  for (uint32_t k = 0; k < from->register_count; k++) {
    machine_register(f, from->types[k]);
  }
  for (size_t k = 0; k < from->object_count; k++) {
    machine_object(f, from->objects[k].size, from->objects[k].alignment);
    f->objects[f->object_count - 1].kept = from->objects[k].kept;
  }
  for (size_t k = 0; k < from->label_count; k++) {
    machine_label(f);
  }
  for (size_t k = 0; k < from->call_count; k++) {
    MachineCall call = from->calls[k];
    uint32_t added = machine_call(f, call, from->arguments + call.arguments);
    MachineCall *made = f->calls + added;
    if (!made->result.type && made->result.size) {
      made->result.reg += at->registers;
    }
    for (uint32_t i = 0; i < made->count; i++) {
      f->arguments[made->arguments + i].reg += at->registers;
    }
  }
  for (size_t k = 0; k < from->switch_count; k++) {
    const MachineSwitch *s = from->switches + k;
    uint32_t added =
        machine_switch(f, s->other + at->labels, from->cases + s->first, s->count);
    for (uint32_t i = 0; i < s->count; i++) {
      f->cases[f->switches[added].first + i].label += at->labels;
    }
  }
}

/* Puts FROM in the place of the call OP at the end of F. */
static void build_in(MachineFunction *f, const MachineFunction *from,
                     const Facts *facts, const MachineOp *call_op) {
  Places at;
  const MachineOp op = *call_op;
  const MachineCall call = f->calls[op.b];
  uint32_t end = machine_label(f);
  f->line = op.line;
  copy_lists(f, from, &at);
  for (uint32_t k = 0; k < call.count; k++) {
    MachineValue argument = f->arguments[call.arguments + k];
    copy_argument(f, at.registers + k, &argument, facts->reads_only,
                  !argument.type && stays_inside(from, k));
  }
  uint32_t *new_place = zeroed(from->count + 1, sizeof *new_place);
  for (size_t i = 0; i < from->count; i++) {
    const MachineOp *old = from->code + i;
    new_place[i] = (uint32_t)f->count;
    if (old->op != MO_RETURN) {
      copy_operation(f, old, &at);
      continue;
    }
    f->line = old->line;
    if (call.never) {
      machine_op(f, MO_UNREACHABLE, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE);
      continue;
    }
    if (old->a != MACHINE_NONE && call.result.type && op.to != MACHINE_NONE) {
      copy_register(f, call.result.type, op.to, old->a + at.registers);
    } else if (old->a != MACHINE_NONE && !call.result.type && call.result.size) {
      move_struct(f, call.result.reg, old->a + at.registers, &call.result);
    }
    machine_op(f, MO_JUMP, 0, MACHINE_NONE, end, MACHINE_NONE);
  }
  for (size_t k = 0; k < from->label_count; k++) {
    uint32_t old = from->labels[k];
    f->labels[at.labels + k] = old == MACHINE_NONE ? old : new_place[old];
  }
  free(new_place);
  machine_place(f, end);
}

/* Goes through the operations of F again and builds in what it calls. */
static void build_in_all(Inliner *in, MachineFunction *f,
                         const unsigned char *callbacks) {
  size_t count = f->count, label_count = f->label_count, inlined = 0;
  size_t size = in->facts[in->u->symbols[f->symbol].function].size;
  for (size_t i = 0; i < count && !inlined; i++) {
    inlined = callbacks ? callbacks[i] : (size_t)wanted(in, f, size, f->code + i, i);
  }
  if (!inlined) {
    return;
  }
  MachineOp *old = f->code;
  uint32_t *new_place = zeroed(count + 1, sizeof *new_place);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (size_t i = 0; i < count; i++) {
    const MachineOp *op = old + i;
    new_place[i] = (uint32_t)f->count;
    if (callbacks ? callbacks[i] : wanted(in, f, size, op, i)) {
      uint32_t callee = in->u->symbols[op->a].function;
      build_in(f, in->u->functions[callee], in->facts + callee, op);
      size += in->facts[callee].size;
    } else {
      *machine_op(f, op->op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = *op;
    }
  }
  for (size_t k = 0; k < label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = new_place[f->labels[k]];
    }
  }
  free(new_place);
  free(old);
}

/* After machine_objects, a callback stored in a local struct may be just
 * copies of a function address. Only follow registers with a single writer.
 * A parameter or the second result of an overflow check is a writer too. */
static void callbacks_in(Inliner *in, MachineFunction *f) {
  uint32_t *defs = zeroed(f->register_count, sizeof *defs);
  unsigned char *take = zeroed(f->count, 1);
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      defs[op->to] = defs[op->to] ? MACHINE_NONE : (uint32_t)i + 1;
    }
    if (op->op == MO_OVERFLOW) {
      defs[op->c] = MACHINE_NONE;
    }
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *call = f->code + i;
    if (call->op != MO_CALL_VALUE) {
      continue;
    }
    uint32_t r = call->a;
    for (int depth = 0;
         depth < 16 && r >= f->parameter_count && defs[r] && defs[r] != MACHINE_NONE;
         depth++) {
      const MachineOp *op = f->code + defs[r] - 1;
      if (op->op == MO_COPY) {
        r = op->a;
        continue;
      }
      if (op->op != MO_SYMBOL || op->value) {
        break;
      }
      const MachineSymbol *symbol = in->u->symbols + op->a;
      if (symbol->place != MD_CODE || symbol->binding != MB_LOCAL) {
        break;
      }
      call->op = MO_CALL;
      call->a = op->a;
      const MachineFunction *target = in->u->functions[symbol->function];
      if (target != f && target->count <= SMALL && !target->call_count &&
          !target->object_count && !target->never_inline &&
          same_types(target, f, f->calls + call->b)) {
        Facts *facts = in->facts + symbol->function;
        measure(in->u, target, facts);
        take[i] = facts->fits;
      }
      break;
    }
  }
  build_in_all(in, f, take);
  free(take);
  free(defs);
}

void machine_callbacks(MachineUnit *u) {
  Inliner in = {.u = u};
  for (size_t i = 0; i < u->function_count; i++) {
    MachineFunction *f = u->functions[i];
    if (!f->call_count) {
      continue;
    }
    for (size_t k = 0; k < f->count; k++) {
      if (f->code[k].op == MO_CALL_VALUE) {
        if (!in.facts) {
          in.facts = zeroed(u->function_count, sizeof *in.facts);
        }
        callbacks_in(&in, f);
        break;
      }
    }
  }
  free(in.facts);
}

/* ---------- the order ---------- */

typedef struct {
  uint32_t function;
  size_t next; /* the operation to look at */
} Visit;

/* Finishes ROOT after everything that it calls. Functions that call each other in a
 * circle are not built into the one that comes last. */
static void finish(Inliner *in, uint32_t root, Visit *stack) {
  size_t depth = 1;
  if (in->facts[root].state) {
    return;
  }
  stack[0] = (Visit){root, 0};
  in->facts[root].state = 1;
  while (depth) {
    Visit *top = stack + depth - 1;
    MachineFunction *f = in->u->functions[top->function];
    uint32_t callee = MACHINE_NONE;
    while (top->next < f->count && callee == MACHINE_NONE) {
      const MachineSymbol *s = called(in->u, f->code + top->next++);
      if (s && !in->facts[s->function].state) {
        callee = s->function;
      }
    }
    if (callee != MACHINE_NONE) {
      in->facts[callee].state = 1;
      stack[depth++] = (Visit){callee, 0};
      continue;
    }
    build_in_all(in, f, NULL);
    measure(in->u, f, in->facts + top->function);
    in->facts[top->function].state = 2;
    depth--;
  }
}

static void count_uses(Inliner *in) {
  const MachineUnit *u = in->u;
  for (size_t i = 0; i < u->function_count; i++) {
    const MachineFunction *f = u->functions[i];
    measure(in->u, f, in->facts + i);
    for (size_t k = 0; k < f->count; k++) {
      const MachineOp *op = f->code + k;
      const MachineSymbol *s = called(u, op);
      if (s) {
        in->facts[s->function].calls++;
      } else if (op->op == MO_SYMBOL && u->symbols[op->a].place == MD_CODE) {
        in->facts[u->symbols[op->a].function].other_uses++;
      }
    }
  }
  for (size_t i = 0; i < u->address_count; i++) {
    const MachineSymbol *s = u->symbols + u->addresses[i].symbol;
    if (s->place == MD_CODE) {
      in->facts[s->function].other_uses++;
    }
  }
}

/* ---------- what is left over ---------- */

typedef struct {
  const MachineUnit *u;
  uint32_t *waiting;
  size_t count;
  unsigned char *used;
} Users;

static void use(Users *users, uint32_t symbol) {
  if (!users->used[symbol]) {
    users->used[symbol] = 1;
    users->waiting[users->count++] = symbol;
  }
}

/* Marks every symbol that another file or a marked symbol can reach. */
static void find_used(Users *users) {
  const MachineUnit *u = users->u;
  for (uint32_t i = 0; i < u->symbol_count; i++) {
    if (u->symbols[i].binding != MB_LOCAL && u->symbols[i].place != MD_UNDEFINED) {
      use(users, i);
    }
  }
  while (users->count) {
    const MachineSymbol *s = u->symbols + users->waiting[--users->count];
    if (s->place == MD_CODE) {
      const MachineFunction *f = u->functions[s->function];
      for (size_t k = 0; k < f->count; k++) {
        if (f->code[k].op == MO_SYMBOL || f->code[k].op == MO_CALL) {
          use(users, f->code[k].a);
        }
      }
    }
    for (uint32_t k = 0; k < s->address_count; k++) {
      use(users, u->addresses[s->first_address + k].symbol);
    }
  }
}

static void remove_functions(MachineUnit *u, const unsigned char *used) {
  /* machine_free knows what belongs to a function. */
  MachineUnit *removed = zeroed(1, sizeof *removed);
  size_t kept = 0;
  removed->functions = zeroed(u->function_count, sizeof *removed->functions);
  for (size_t i = 0; i < u->function_count; i++) {
    MachineFunction *f = u->functions[i];
    if (used[f->symbol]) {
      u->symbols[f->symbol].function = (uint32_t)kept;
      u->functions[kept++] = f;
    } else {
      removed->functions[removed->function_count++] = f;
    }
  }
  u->function_count = kept;
  machine_free(removed);
}

static void remove_unused(MachineUnit *u) {
  Users users = {u, zeroed(u->symbol_count, sizeof(uint32_t)), 0,
                 zeroed(u->symbol_count, 1)};
  uint32_t *numbers = zeroed(u->symbol_count, sizeof *numbers);
  size_t symbols = 0, addresses = 0;
  MachineAddress *old = u->addresses;
  find_used(&users);
  remove_functions(u, users.used);
  u->addresses = zeroed(u->address_count, sizeof *u->addresses);
  for (size_t i = 0; i < u->symbol_count; i++) {
    MachineSymbol s = u->symbols[i];
    if (!users.used[i]) {
      continue;
    }
    if (s.address_count) {
      memcpy(u->addresses + addresses, old + s.first_address,
             s.address_count * sizeof *old);
    }
    s.first_address = (uint32_t)addresses;
    addresses += s.address_count;
    numbers[i] = (uint32_t)symbols;
    u->symbols[symbols++] = s;
  }
  u->address_capacity = u->address_count;
  u->symbol_count = symbols;
  u->address_count = addresses;
  for (size_t i = 0; i < addresses; i++) {
    u->addresses[i].symbol = numbers[u->addresses[i].symbol];
  }
  for (size_t i = 0; i < u->function_count; i++) {
    MachineFunction *f = u->functions[i];
    f->symbol = numbers[f->symbol];
    for (size_t k = 0; k < f->count; k++) {
      if (f->code[k].op == MO_SYMBOL || f->code[k].op == MO_CALL) {
        f->code[k].a = numbers[f->code[k].a];
      }
    }
  }
  free(old);
  free(numbers);
  free(users.used);
  free(users.waiting);
}

/* ---------- strcmp ---------- */

static int compares_strings(const MachineUnit *u, const MachineFunction *f,
                            const MachineOp *op) {
  if (op->op != MO_CALL || op->to == MACHINE_NONE ||
      u->symbols[op->a].place != MD_UNDEFINED ||
      strcmp(u->symbols[op->a].name, "strcmp")) {
    return 0;
  }
  const MachineCall *call = f->calls + op->b;
  const MachineValue *arguments = f->arguments + call->arguments;
  return call->count == 2 && !call->variadic && call->result.type == MT_I32 &&
         arguments[0].type == MT_I64 && arguments[1].type == MT_I64;
}

static uint32_t byte_at(MachineFunction *f, uint32_t address) {
  uint32_t to = machine_register(f, MT_I32);
  MachineOp *op = machine_op(f, MO_LOAD, MT_I32, to, address, MACHINE_NONE);
  op->kind = ML_U8;
  op->aliases = 1;
  return to;
}

/* What the operations do with each register. */
typedef struct {
  const MachineOp *op;
  char *is_zero; /* 1: it is always 0, 2: it gets something else */
  char *counts;  /* More matters than whether it is 0. */
} Tests;

static void note_test(void *data, uint32_t *reg) {
  Tests *t = data;
  const MachineOp *op = t->op;
  int is_test = op->op == MO_BRANCH || (op->op == MO_SELECT && reg == &op->a) ||
                (op->op == MO_COMPARE && (op->kind == MC_EQ || op->kind == MC_NE) &&
                 op->type == MT_I32 && t->is_zero[reg == &op->a ? op->b : op->a] == 1);
  t->counts[*reg] |= !is_test;
}

static Tests find_tests(MachineFunction *f) {
  Tests t = {.is_zero = zeroed(f->register_count, 1),
             .counts = zeroed(f->register_count, 1)};
  memset(t.is_zero, 2, f->parameter_count); /* The first registers are parameters. */
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      int is_zero = op->op == MO_CONST && op->type == MT_I32 && !machine_number(op);
      t.is_zero[op->to] |= is_zero ? 1 : 2;
    }
    if (op->op == MO_OVERFLOW) {
      t.is_zero[op->c] = 2;
    }
  }
  for (size_t i = 0; i < f->count; i++) {
    t.op = f->code + i;
    machine_reads(f, f->code + i, note_test, &t);
  }
  return t;
}

/* The operations of OLD that a jump back goes around. */
static char *find_repeated(const MachineFunction *f, const MachineOp *old,
                           size_t count) {
  char *repeated = zeroed(count + 1, 1);
  uint32_t first = MACHINE_NONE; /* the furthest that a later jump goes back to */
  for (size_t i = count; i--;) {
    const MachineOp *op = old + i;
    uint32_t to[2] = {MACHINE_NONE, MACHINE_NONE};
    if (op->op == MO_JUMP) {
      to[0] = f->labels[op->a];
    } else if (op->op == MO_BRANCH) {
      to[0] = f->labels[op->b];
      to[1] = f->labels[op->c];
    }
    for (int k = 0; k < 2; k++) {
      if (to[k] <= i && to[k] < first) {
        first = to[k];
      }
    }
    repeated[i] = first <= i;
  }
  return repeated;
}

/* Two strings whose first bytes X and Y are the same. The next few are compared in
 * place too: short strings need no call, and one that was just written byte by byte
 * does not have to reach the cache before a vector can read it. Falls through to the
 * call. */
static void compare_next_bytes(MachineFunction *f, const MachineValue *arguments,
                               uint32_t to, uint32_t x, int counts, uint32_t other,
                               uint32_t end) {
  enum { MOST_BYTES = 8 };

  uint32_t head = machine_label(f), equal = machine_label(f), on = machine_label(f);
  uint32_t next = machine_label(f), call = machine_label(f);
  uint32_t at = machine_register(f, MT_I64), one = machine_register(f, MT_I64);
  uint32_t most = machine_register(f, MT_I64), more = machine_register(f, MT_I32);
  machine_op(f, MO_CONST, MT_I64, at, MACHINE_NONE, MACHINE_NONE)->value = 1;
  machine_op(f, MO_CONST, MT_I64, one, MACHINE_NONE, MACHINE_NONE)->value = 1;
  machine_op(f, MO_CONST, MT_I64, most, MACHINE_NONE, MACHINE_NONE)->value = MOST_BYTES;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, x, head)->c = equal;

  machine_place(f, head);
  uint32_t bytes[2];
  for (int k = 0; k < 2; k++) {
    uint32_t address = machine_register(f, MT_I64);
    machine_op(f, MO_ADD, MT_I64, address, arguments[k].reg, at);
    bytes[k] = byte_at(f, address);
  }
  uint32_t differ = machine_register(f, MT_I32);
  machine_op(f, MO_COMPARE, MT_I32, differ, bytes[0], bytes[1])->kind = MC_NE;
  uint32_t unlike = counts ? machine_label(f) : other;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, differ, unlike)->c = on;
  machine_place(f, on);
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, bytes[0], next)->c = equal;
  machine_place(f, next);
  machine_op(f, MO_ADD, MT_I64, at, at, one);
  machine_op(f, MO_COMPARE, MT_I64, more, at, most)->kind = MC_ULT;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, more, head)->c = call;

  if (counts) {
    machine_place(f, unlike);
    machine_op(f, MO_SUB, MT_I32, to, bytes[0], bytes[1]);
    machine_op(f, MO_JUMP, 0, MACHINE_NONE, end, MACHINE_NONE);
  }
  machine_place(f, equal);
  machine_op(f, MO_CONST, MT_I32, to, MACHINE_NONE, MACHINE_NONE)->value = 0;
  machine_op(f, MO_JUMP, 0, MACHINE_NONE, end, MACHINE_NONE);
  machine_place(f, call);
}

/* Compares the first bytes in front of each strcmp, which usually are different. Then
 * there is no call. In a loop, a few more follow. The result is their difference, or 1
 * if only 0 matters. */
static void compare_first_bytes(const MachineUnit *u, MachineFunction *f) {
  size_t count = f->count, label_count = f->label_count, calls = 0;
  for (size_t i = 0; i < count && !calls; i++) {
    calls = (size_t)compares_strings(u, f, f->code + i);
  }
  if (!calls || f->cold) {
    return;
  }
  Tests tests = find_tests(f);
  MachineOp *old = f->code;
  char *repeated = find_repeated(f, old, count);
  uint32_t *new_place = zeroed(count + 1, sizeof *new_place);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (size_t i = 0; i < count; i++) {
    const MachineOp op = old[i];
    uint32_t end = MACHINE_NONE;
    new_place[i] = (uint32_t)f->count;
    if (compares_strings(u, f, &op)) {
      const MachineValue *arguments = f->arguments + f->calls[op.b].arguments;
      uint32_t same = machine_label(f), other = MACHINE_NONE;
      end = machine_label(f);
      f->line = op.line;
      uint32_t a = byte_at(f, arguments[0].reg);
      uint32_t b = byte_at(f, arguments[1].reg);
      if (tests.counts[op.to]) {
        machine_op(f, MO_SUB, MT_I32, op.to, a, b);
        machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, op.to, end)->c = same;
      } else {
        uint32_t differ = machine_register(f, MT_I32);
        other = machine_label(f);
        machine_op(f, MO_COMPARE, MT_I32, differ, a, b)->kind = MC_NE;
        machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, differ, other)->c = same;
        machine_place(f, other);
        machine_op(f, MO_CONST, MT_I32, op.to, MACHINE_NONE, MACHINE_NONE)->value = 1;
        machine_op(f, MO_JUMP, 0, MACHINE_NONE, end, MACHINE_NONE);
      }
      machine_place(f, same);
      if (repeated[i]) {
        MachineValue strings[2] = {arguments[0], arguments[1]};
        compare_next_bytes(f, strings, op.to, a, tests.counts[op.to], other, end);
      }
    }
    *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    if (end != MACHINE_NONE) {
      machine_place(f, end);
    }
  }
  for (size_t k = 0; k < label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = new_place[f->labels[k]];
    }
  }
  free(new_place);
  free(repeated);
  free(old);
  free(tests.is_zero);
  free(tests.counts);
}

void machine_inline(MachineUnit *u, int level) {
  Inliner in = {u, zeroed(u->function_count, sizeof *in.facts), level};
  Visit *stack = zeroed(u->function_count, sizeof *stack);
  count_uses(&in);
  for (uint32_t i = 0; i < u->function_count; i++) {
    finish(&in, i, stack);
  }
  for (uint32_t i = 0; i < u->function_count && level > 1; i++) {
    compare_first_bytes(u, u->functions[i]);
  }
  free(stack);
  free(in.facts);
  remove_unused(u);
}
