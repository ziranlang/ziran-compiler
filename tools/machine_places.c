/* Runs the code of every kind of step with every place its operands may have.
 *
 *   machine_places FIRST COUNT SIZE [PART PARTS]
 *
 * The shapes of steps come from random programs of tools/machine_random.c. For each one
 * this goes through all ways to put its operands in rax, rcx, rdx, another register or
 * the frame that spare.c allows. The code of the rules must give the same as with all
 * operands in other registers, and must leave alone what spare.c says is not lost.
 * tests/test_machine_places.py builds this, with --wrap=machine_registers. */
#define _GNU_SOURCE
#include "../machine/spare.c"
#include "../machine/machine.h"
#include "machine_random.h"
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

_Noreturn void zx_error(const char *format, ...) {
  va_list list;
  va_start(list, format);
  vfprintf(stderr, format, list);
  va_end(list);
  fputc('\n', stderr);
  exit(2);
}

/* ---------- shapes ---------- */

/* The operands of a step. The results come first. */
enum { TO, TO2, X, Y, BASE, INDEX, ROLES };

typedef struct {
  MachineStep step;           /* Each operand that is a value has its role as number, */
  unsigned char types[ROLES]; /* MT_, or 0 if it is no value, */
  unsigned char same[ROLES];  /* or that of the first role with the same value. */
} Shape;

static Shape shapes[20000];
static size_t shape_count;

static void get_operands(const MachineStep *p, uint32_t *operands) {
  operands[TO] = p->to;
  operands[TO2] = p->kind == K_OVERFLOW ? p->to2 : V_NONE;
  operands[X] = p->x;
  operands[Y] = p->y;
  operands[BASE] = p->base;
  operands[INDEX] = p->index;
}

/* Numbers of the same size give the same instructions. */
static int64_t usual_number(const MachineStep *p) {
  int64_t value = p->value;
  if (p->kind == K_NUMBER) {
    return !value                              ? 0
           : value == (int32_t)value           ? (value < 0 ? -5 : 5)
           : value == (int64_t)(uint32_t)value ? 0x90000000
                                               : 0x123456789abcdef0;
  }
  if (p->kind == K_COPY || p->kind == K_CLEAR || p->kind == K_VECTOR) {
    return value;
  }
  if (p->x != V_NUMBER && p->y != V_NUMBER) {
    return 0;
  }
  if (p->kind == K_SHIFT || (value >= -1 && value <= 1) || value == 255 ||
      value == 65535 || value == 128 || value == -128) {
    return p->kind == K_SHIFT && value > 1 ? 5 : value;
  }
  int64_t size = value >= -128 && value < 128 ? 77 : 70000;
  return value < 0 ? -size : size;
}

/* Calls, tables and the like have no code of their own to run, and the rest may lose
 * all three registers anyway. */
static int is_checked(const MachineStep *p) {
  switch (p->kind) {
  case K_MOVE:
  case K_NUMBER:
  case K_ADDRESS:
  case K_LOAD:
  case K_STORE:
  case K_ALU:
  case K_ALU_STORE:
  case K_SHIFT:
  case K_DIVIDE:
  case K_NEGATE:
  case K_INVERT:
  case K_COMPARE:
  case K_BRANCH:
  case K_SELECT:
  case K_FLOAT:
  case K_CONVERT:
  case K_BITS:
  case K_OVERFLOW:
  case K_COPY:
  case K_CLEAR:
  case K_VECTOR:
    return 1;
  default:
    return 0;
  }
}

/* Whether base and index are an address, which can also be that of a symbol. */
static int has_address(const MachineStep *p) {
  return p->kind != K_SELECT && p->kind != K_VECTOR && p->kind != K_COPY &&
         p->kind != K_CLEAR;
}

static void add(const Shape *s) {
  for (size_t k = 0; k < shape_count; k++) {
    if (!memcmp(shapes + k, s, sizeof *s)) {
      return;
    }
  }
  if (shape_count == sizeof shapes / sizeof *shapes) {
    zx_error("too many shapes");
  }
  shapes[shape_count++] = *s;
}

static void add_shape(const MachineWork *work, const MachineStep *p) {
  Shape s;
  memset(&s, 0, sizeof s); /* Shapes are compared as bytes. */
  s.step = *p;
  uint32_t operands[ROLES];
  uint32_t *into[ROLES] = {&s.step.to, &s.step.to2,  &s.step.x,
                           &s.step.y,  &s.step.base, &s.step.index};
  get_operands(p, operands);
  for (unsigned k = 0; k < ROLES; k++) {
    s.same[k] = (unsigned char)k;
    *into[k] = operands[k];
    if (!IS_VALUE(operands[k])) {
      continue;
    }
    s.types[k] = work->f->types[operands[k]];
    unsigned first = 0;
    while (operands[first] != operands[k]) {
      first++;
    }
    s.same[k] = (unsigned char)first;
    *into[k] = first;
  }
  if (p->kind != K_SELECT && s.types[BASE] && s.types[INDEX] && s.same[INDEX] == BASE) {
    return; /* no address in the memory here */
  }
  s.step.line = s.step.target = s.step.symbol = s.step.other = s.step.stays = 0;
  s.step.absolute = 0;
  s.step.from = p->from ? 32 : 0;
  s.step.offset = p->base == V_NONE || !p->offset        ? 0
                  : p->offset >= -128 && p->offset < 128 ? 16
                                                         : 160;
  s.step.value = usual_number(p);
  add(&s);
  if ((s.types[BASE] || p->base == V_STACK) && has_address(p)) {
    /* The random programs hardly calculate with a symbol's memory. */
    s.step.absolute = s.types[BASE] != 0;
    if (s.types[BASE]) {
      add(&s);
    }
    if (s.types[INDEX]) {
      Shape bare = s;
      bare.step.absolute = 1;
      bare.step.base = V_NONE;
      bare.types[BASE] = 0;
      bare.same[BASE] = BASE;
      add(&bare);
    }
    s.step.absolute = 0;
    s.step.base = V_SYMBOL;
    s.step.index = V_NONE;
    s.step.scale = s.types[BASE] = s.types[INDEX] = 0;
    s.same[BASE] = BASE;
    s.same[INDEX] = INDEX;
    add(&s);
  }
}

void __real_machine_registers(MachineWork *);
void __wrap_machine_registers(MachineWork *);

void __wrap_machine_registers(MachineWork *work) {
  for (size_t i = 0; i < work->step_count; i++) {
    if (is_checked(work->steps + i)) {
      add_shape(work, work->steps + i);
    }
  }
  __real_machine_registers(work);
}

/* ---------- code that runs with given registers ---------- */

enum { RBX = 3, RSP = 4, REGISTERS = 16, OWN_XMM = 3 };

typedef struct {
  uint64_t general[REGISTERS];
  uint64_t xmm[REGISTERS][2];
} State;

State places_before, places_after;
uint64_t places_stack, places_code;
void places_enter(void);
void places_leave(void);

__asm__(".text\n"
        "places_enter:\n"
        " push %rbx\n push %rbp\n push %r12\n push %r13\n push %r14\n push %r15\n"
        " mov %rsp, places_stack(%rip)\n"
        " .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
        " movups 128+16*\\n+places_before(%rip), %xmm\\n\n"
        " .endr\n"
        " mov places_before+0(%rip), %rax\n mov places_before+8(%rip), %rcx\n"
        " mov places_before+16(%rip), %rdx\n mov places_before+24(%rip), %rbx\n"
        " mov places_before+32(%rip), %rsp\n mov places_before+40(%rip), %rbp\n"
        " mov places_before+48(%rip), %rsi\n mov places_before+56(%rip), %rdi\n"
        " .irp n, 8,9,10,11,12,13,14,15\n"
        " mov 8*\\n+places_before(%rip), %r\\n\n"
        " .endr\n"
        " jmp *places_code(%rip)\n"
        "places_leave:\n"
        " mov %rax, places_after+0(%rip)\n mov %rcx, places_after+8(%rip)\n"
        " mov %rdx, places_after+16(%rip)\n mov %rbx, places_after+24(%rip)\n"
        " mov %rsp, places_after+32(%rip)\n mov %rbp, places_after+40(%rip)\n"
        " mov %rsi, places_after+48(%rip)\n mov %rdi, places_after+56(%rip)\n"
        " .irp n, 8,9,10,11,12,13,14,15\n"
        " mov %r\\n, 8*\\n+places_after(%rip)\n"
        " .endr\n"
        " .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15\n"
        " movups %xmm\\n, 128+16*\\n+places_after(%rip)\n"
        " .endr\n"
        " mov places_stack(%rip), %rsp\n"
        " pop %r15\n pop %r14\n pop %r13\n pop %r12\n pop %rbp\n pop %rbx\n"
        " ret\n");

/* Memory near address 0x10000000, so that code reaches the data by a relocation. */
enum {
  DATA = 4096,
  DATA_SIZE = 2048,
  MIDDLE = DATA + DATA_SIZE / 2, /* where the address of a step is */
  FRAME = 9000,
  FRAME_SIZE = 1024,
  SLOTS = 256, /* in the frame, above the arguments of calls */
  OBJECT = 512,
  OBJECT_SIZE = 256,
  ALL = 16384
};

static unsigned char *area;
static sigjmp_buf stopped;

static void stop(int signal) {
  (void)signal;
  siglongjmp(stopped, 1);
}

static void prepare(void) {
  static unsigned char other_stack[65536];
  static const int signals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP};
  area = mmap((void *)0x10000000, ALL, PROT_READ | PROT_WRITE | PROT_EXEC,
              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (area == MAP_FAILED) {
    zx_error("no memory for code");
  }
  sigaltstack(&(stack_t){.ss_sp = other_stack, .ss_size = sizeof other_stack}, NULL);
  struct sigaction action = {.sa_handler = stop, .sa_flags = SA_ONSTACK | SA_NODEFER};
  for (size_t k = 0; k < sizeof signals / sizeof *signals; k++) {
    sigaction(signals[k], &action, NULL);
  }
}

/* ---------- values ---------- */

typedef struct {
  uint64_t values[ROLES][2];
  unsigned char data[DATA_SIZE], frame[FRAME_SIZE];
} Input;

typedef struct {
  uint64_t results[2][2];
  uint64_t way; /* that a branch goes */
  unsigned char data[DATA_SIZE], object[OBJECT_SIZE];
  int is_clean[2]; /* The upper half of an i32 in a register is 0. */
} Output;

static uint64_t next(void) {
  static uint64_t state = 88172645463325252u;
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return state;
}

static uint64_t bits_of_number(unsigned type, double number) {
  union {
    double wide;
    float narrow;
    uint64_t bits;
  } made = {0};

  if (type == MT_F32) {
    made.narrow = (float)number;
  } else {
    made.wide = number;
  }
  return made.bits;
}

static uint64_t some_value(unsigned type) {
  static const int64_t integers[] = {
      0, 1, -1, 2, 77, -77, 127, 255, 65535, 70000, -70000, INT32_MAX, INT32_MIN};
  static const double numbers[] = {0, 1, -1, 77.5, 3e9, 12345.25, -0.0, 1e18};
  if (type >= MT_F32) {
    return bits_of_number(type, numbers[next() % 8]);
  }
  uint64_t value = next() % 3 ? (uint64_t)integers[next() % 13] : next();
  /* The upper half of an i32 can be anything. */
  return type == MT_I32 ? (uint32_t)value | next() << 32 : value;
}

/* Values that the step has a defined result for. */
static void make_input(const Shape *s, Input *in) {
  const MachineStep *p = &s->step;
  uint64_t at = (uint64_t)(area + MIDDLE);
  for (size_t k = 0; k < sizeof in->data; k++) {
    in->data[k] = (unsigned char)next();
  }
  for (size_t k = 0; k < sizeof in->frame; k++) {
    in->frame[k] = (unsigned char)next();
  }
  for (unsigned k = 0; k < ROLES; k++) {
    in->values[k][0] = some_value(s->types[k]);
    in->values[k][1] = next();
  }
  if (p->kind == K_FLOAT) {
    uint64_t bits = bits_of_number(p->type, 2.25);
    bits |= p->type == MT_F32 ? bits << 32 : 0;
    for (size_t k = 0; k < sizeof in->data; k += sizeof bits) {
      memcpy(in->data + k, &bits, sizeof bits);
    }
  } else if (p->kind == K_DIVIDE) {
    in->values[Y][0] = next() % 2 ? 3 : (uint64_t)-7;
  } else if (p->kind == K_BITS && (p->detail == B_CLZ || p->detail == B_CTZ)) {
    in->values[X][0] |= 16;
  } else if (p->kind == K_CONVERT && p->type >= MT_F32 && p->result < MT_F32) {
    in->values[X][0] = bits_of_number(p->type, next() % 2 ? 77.5 : 12345.25);
  } else if (p->kind == K_CONVERT && p->flags & STEP_CLEAN) {
    in->values[X][0] = (uint32_t)in->values[X][0];
  } else if (p->kind == K_COPY) {
    in->values[X][0] = at - DATA_SIZE / 4 - (uint64_t)(int64_t)p->from;
  }
  if (p->kind != K_SELECT && p->kind != K_VECTOR) {
    in->values[INDEX][0] =
        s->types[INDEX] == MT_I64 && next() % 2 ? (uint64_t)-3 : next() % 8;
    if (s->types[BASE]) {
      in->values[BASE][0] =
          at - (uint64_t)(int64_t)p->offset - (p->absolute ? (uint64_t)area : 0);
    }
  }
  /* Operands that are the same value. An address decides. */
  for (unsigned k = X; k < ROLES; k++) {
    for (unsigned n = X; n < k; n++) {
      if (s->types[k] && s->types[n] && s->same[k] == s->same[n]) {
        int from_later = k >= BASE && p->kind != K_SELECT && p->kind != K_VECTOR;
        memcpy(in->values[from_later ? n : k], in->values[from_later ? k : n],
               sizeof *in->values);
      }
    }
  }
}

/* ---------- running a step ---------- */

typedef struct {
  MachineWork work;
  MachineItems items;
  MachineCode code;
  size_t first_relocation;
  unsigned turn;
} Built;

static int is_in_xmm(const Shape *s, unsigned role) {
  return s->types[role] >= MT_F32;
}

static unsigned slot_size(unsigned type) {
  return type == MT_V128 ? 16 : type == MT_I32 || type == MT_F32 ? 4 : 8;
}

static MachineStep plain_step(unsigned kind) {
  return (MachineStep){.kind = (unsigned char)kind,
                       .type = MT_I32,
                       .result = MT_I32,
                       .to = V_NONE,
                       .to2 = V_NONE,
                       .x = V_NONE,
                       .y = V_NONE,
                       .base = V_NONE,
                       .index = V_NONE};
}

/* The code of the step with its operands at PLACES. A branch sets rbx to 1 or 2. */
static void build(Built *b, const Shape *s, const uint32_t *places) {
  static MachineSymbol symbol = {.place = MD_DATA};
  static MachineUnit unit = {.symbols = &symbol, .symbol_count = 1};
  static MachineMemory memory;
  MachineStep steps[8];
  size_t count = 0;
  unsigned char types[ROLES + 1];
  uint32_t all_places[ROLES + 1], object = OBJECT + OBJECT_SIZE / 2;
  memcpy(types, s->types, sizeof s->types);
  memcpy(all_places, places, ROLES * sizeof *places);
  types[ROLES] = MT_I32;
  all_places[ROLES] = RBX;
  object = s->step.kind == K_COPY ? OBJECT : object - (uint32_t)s->step.offset;
  steps[count++] = s->step;
  if (s->step.kind == K_BRANCH) {
    steps[0].target = 1;
    for (uint32_t way = 0; way < 2; way++) {
      steps[count] = plain_step(S_LABEL);
      steps[count++].target = way;
      steps[count] = plain_step(K_NUMBER);
      steps[count].to = ROLES;
      steps[count++].value = way + 1;
      if (!way) {
        steps[count] = plain_step(K_JUMP);
        steps[count++].target = 2;
      }
    }
    steps[count] = plain_step(S_LABEL);
    steps[count++].target = 2;
  }
  MachineFunction function = {.types = types};
  machine_reset(&memory);
  b->work = (MachineWork){.memory = &memory,
                          .unit = &unit,
                          .f = &function,
                          .steps = steps,
                          .step_count = count,
                          .label_count = 3,
                          .places = all_places,
                          .object_place = &object};
  b->items.count = 0;
  /* The number of the relocation is that of a register here: one must not be taken for
   * the other. */
  b->turn++;
  b->first_relocation = 0;
  for (unsigned k = 0; k < ROLES; k++) {
    uint32_t place = places[(b->turn + k) % ROLES];
    b->first_relocation = place < REGISTERS ? place : b->first_relocation;
  }
  b->items.relocation_count = b->first_relocation;
  machine_items(&b->work, &b->items);
  machine_rules(&b->items, &b->code);
}

static void release(Built *b) {
  free(b->code.code);
  free(b->code.sizes);
  free(b->code.places);
}

static void put_code(const Built *b, const Shape *s) {
  static const unsigned char jump[] = {0xff, 0x25, 0, 0, 0, 0};
  void (*back)(void) = places_leave;
  memcpy(area, b->code.code, b->code.size);
  memcpy(area + b->code.size, jump, sizeof jump);
  memcpy(area + b->code.size + sizeof jump, &back, sizeof back);
  for (size_t k = b->first_relocation; k < b->items.relocation_count; k++) {
    uint32_t at = b->code.places[RELOCATION_WORDS * k],
             after = b->code.places[RELOCATION_WORDS * k + 1];
    int64_t to = MIDDLE - s->step.offset + b->items.relocations[k].addend;
    if (s->step.absolute) {
      to = (int64_t)area + (s->types[BASE] ? b->items.relocations[k].addend : to);
    } else {
      to -= (int64_t)after + at;
    }
    int32_t distance = (int32_t)to;
    memcpy(area + at, &distance, sizeof distance);
  }
}

/* Returns 0 if the code did something forbidden. */
static int run(const Built *b, const Shape *s, const uint32_t *places, const Input *in,
               Output *out) {
  put_code(b, s);
  memcpy(area + DATA, in->data, DATA_SIZE);
  memcpy(area + FRAME, in->frame, FRAME_SIZE);
  for (unsigned k = 0; k < REGISTERS; k++) {
    places_before.general[k] = 0xabcd000000000000u + k * 0x0101010101u;
    places_before.xmm[k][0] = places_before.xmm[k][1] = bits_of_number(MT_F64, k + 0.5);
  }
  places_before.general[RSP] = (uint64_t)(area + FRAME);
  for (unsigned k = X; k < ROLES; k++) {
    if (!s->types[k]) {
      continue;
    }
    if (places[k] >= AT_FRAME) {
      memcpy(area + FRAME + (places[k] - AT_FRAME), in->values[k],
             slot_size(s->types[k]));
    } else if (is_in_xmm(s, k)) {
      memcpy(places_before.xmm[places[k]], in->values[k], sizeof in->values[k]);
    } else {
      places_before.general[places[k]] = in->values[k][0];
    }
  }
  places_code = (uint64_t)area;
  if (sigsetjmp(stopped, 1)) {
    return 0;
  }
  places_enter();
  memset(out, 0, sizeof *out);
  for (unsigned k = TO; k <= TO2; k++) {
    if (!s->types[k]) {
      continue;
    }
    uint64_t found = 0;
    if (places[k] >= AT_FRAME) {
      memcpy(out->results[k], area + FRAME + (places[k] - AT_FRAME),
             slot_size(s->types[k]));
      out->is_clean[k] = 1;
    } else if (is_in_xmm(s, k)) {
      memcpy(out->results[k], places_after.xmm[places[k]], slot_size(s->types[k]));
      out->is_clean[k] = 1;
    } else {
      found = places_after.general[places[k]];
      memcpy(out->results[k], &found, slot_size(s->types[k]));
      out->is_clean[k] = s->types[k] == MT_I64 || !(found >> 32);
    }
  }
  out->way = s->step.kind == K_BRANCH ? places_after.general[RBX] : 0;
  memcpy(out->data, area + DATA, DATA_SIZE);
  memcpy(out->object, area + FRAME + OBJECT, OBJECT_SIZE);
  return 1;
}

/* ---------- what spare.c allows ---------- */

/* All operands are read for the last time. */
static int may_be(const Shape *s, const uint32_t *places, Needs *needs) {
  static Value values[ROLES];
  uint32_t all_places[ROLES];
  MachineStep step = s->step;
  MachineWork work = {.steps = &step, .step_count = 1, .places = all_places};
  Registers registers = {.w = &work, .values = values, .count = ROLES};
  Spare spare = {.r = &registers, .w = &work, .needs = needs};
  memcpy(all_places, places, sizeof all_places);
  for (uint32_t k = 0; k < ROLES; k++) {
    values[k].same = k;
  }
  *needs = needs_of(&spare, &step);
  for (uint32_t k = 0; k < ROLES; k++) {
    if (!s->types[k] || is_in_xmm(s, k) || s->same[k] != k || places[k] >= SPARE) {
      continue;
    }
    int is_read = 0;
    for (unsigned n = X; n < ROLES; n++) {
      is_read |= s->types[n] && s->same[n] == k;
    }
    if (!is_allowed(&spare, 0, k, places[k], is_read, k <= TO2)) {
      return 0;
    }
  }
  return 1;
}

/* What the code changed that somebody else can have there, or NULL. */
static const char *lost(const Shape *s, const uint32_t *places, const Needs *needs,
                        const Input *in) {
  static char text[64];
  for (uint32_t reg = 0; reg < REGISTERS; reg++) {
    int general = reg < SPARE && needs->lost >> reg & 1, xmm = reg < OWN_XMM;
    for (unsigned k = TO; k <= TO2; k++) {
      if (s->types[k] && places[k] == reg) {
        *(is_in_xmm(s, k) ? &xmm : &general) = 1;
      }
    }
    general |= reg == RBX && s->step.kind == K_BRANCH;
    if ((!general && places_before.general[reg] != places_after.general[reg]) ||
        (!xmm && memcmp(places_before.xmm[reg], places_after.xmm[reg], 16))) {
      snprintf(text, sizeof text, "register %u or xmm%u is lost", reg, reg);
      return text;
    }
  }
  for (unsigned k = X; k < ROLES; k++) {
    if (s->types[k] && places[k] >= AT_FRAME && places[k] != places[TO] &&
        places[k] != places[TO2] &&
        memcmp(area + FRAME + (places[k] - AT_FRAME), in->values[k],
               slot_size(s->types[k]))) {
      return "an operand in the frame is lost";
    }
  }
  return NULL;
}

/* ---------- all places ---------- */

enum { INPUTS = 4, PLACES = SPARE + 2 };

typedef struct {
  const Shape *shape;
  Input inputs[INPUTS];
  Output wanted[INPUTS];
  Built built;
} Check;

static size_t allowed, refused, wrong;

static void report(const Shape *s, const uint32_t *places, const char *what) {
  static const char *names[] = {"to", "to2", "x", "y", "base", "index"};
  const MachineStep *p = &s->step;
  uint32_t operands[ROLES];
  get_operands(p, operands);
  if (++wrong > 40) {
    return;
  }
  printf(
      "%s: kind %u, type %u, result %u, detail %u, flags %u, value %lld, offset %d%s:",
      what, p->kind, p->type, p->result, p->detail, p->flags, (long long)p->value,
      p->offset, p->absolute ? " from a symbol" : "");
  for (unsigned k = 0; k < ROLES; k++) {
    if (s->types[k]) {
      printf(" %s %s%u", names[k],
             places[k] >= AT_FRAME ? "frame+"
             : is_in_xmm(s, k)     ? "xmm"
                                   : "r",
             places[k] & 0xffff);
    } else if (operands[k] != V_NONE) {
      printf(" %s V-%u", names[k], UINT32_MAX - operands[k]);
    }
  }
  printf("\n");
}

static void check_places(Check *c, const uint32_t *places) {
  const Shape *s = c->shape;
  Needs needs;
  if (!may_be(s, places, &needs)) {
    refused++;
    return;
  }
  allowed++;
  build(&c->built, s, places);
  const char *what = NULL;
  for (int n = 0; n < INPUTS && !what; n++) {
    static Output got;
    const Output *wanted = c->wanted + n;
    if (!run(&c->built, s, places, c->inputs + n, &got)) {
      what = "a signal";
    } else if (memcmp(got.results, wanted->results, sizeof got.results) ||
               got.way != wanted->way ||
               memcmp(got.data, wanted->data, sizeof got.data) ||
               memcmp(got.object, wanted->object, sizeof got.object)) {
      what = "another result";
    } else if (s->step.kind != K_MOVE && (got.is_clean[TO] < wanted->is_clean[TO] ||
                                          got.is_clean[TO2] < wanted->is_clean[TO2])) {
      what = "the upper half is not clear"; /* which select.c may count on */
    } else {
      what = lost(s, places, &needs, c->inputs + n);
    }
  }
  release(&c->built);
  if (what) {
    report(s, places, what);
  }
}

/* The place of a role for a CHOICE: rax, rcx, rdx, a register of its own, the frame, or
 * for a result that of an operand. Returns 0 if there is none. */
static int choose(const Shape *s, unsigned role, unsigned choice, uint32_t *places) {
  static const unsigned char own[ROLES] = {8, 9, 10, 11, 13, 14};
  if (choice < SPARE) {
    places[role] = choice;
    return !is_in_xmm(s, role);
  }
  if (choice < PLACES) {
    places[role] = choice > SPARE       ? AT_FRAME + SLOTS + 16 * role
                   : is_in_xmm(s, role) ? OWN_XMM + role
                                        : own[role];
    return 1;
  }
  unsigned with = X + choice - PLACES;
  if (!s->types[with] || s->same[with] != with ||
      is_in_xmm(s, with) != is_in_xmm(s, role) || places[with] < SPARE ||
      (places[with] >= AT_FRAME &&
       (s->types[with] == MT_V128) != (s->types[role] == MT_V128))) {
    return 0;
  }
  places[role] = places[with];
  return 1;
}

/* Whether no two values that are alive at once share a place. */
static int is_possible(const Shape *s, const uint32_t *places) {
  for (unsigned k = 0; k < ROLES; k++) {
    for (unsigned n = 0; n < k; n++) {
      if (!s->types[k] || !s->types[n] || s->same[k] == s->same[n] ||
          places[k] != places[n] || is_in_xmm(s, k) != is_in_xmm(s, n)) {
        continue;
      }
      int is_result = s->same[n] <= TO2 && s->same[k] > TO2;
      for (unsigned other = X; other < ROLES; other++) {
        /* The result has the place of an operand, but is one itself. */
        is_result &= !s->types[other] || s->same[other] != s->same[n];
      }
      if (!is_result) {
        return 0;
      }
    }
  }
  return 1;
}

static void check_shape(const Shape *s) {
  static Check c;
  uint32_t places[ROLES];
  unsigned choices[ROLES], choice[ROLES] = {0};
  c.shape = s;
  for (unsigned k = 0; k < ROLES; k++) {
    places[k] = AT_NONE;
    choices[k] = !s->types[k] || s->same[k] != k ? 1
                 : k <= TO2                      ? PLACES + ROLES - X
                                                 : PLACES;
    if (s->types[k]) {
      choose(s, s->same[k], SPARE, places);
      places[k] = places[s->same[k]];
    }
  }
  build(&c.built, s, places);
  for (int n = 0; n < INPUTS; n++) {
    make_input(s, c.inputs + n);
    if (!run(&c.built, s, places, c.inputs + n, c.wanted + n)) {
      zx_error("step %u stops with a signal in ordinary registers", s->step.kind);
    }
  }
  release(&c.built);
  for (;;) {
    int fine = 1;
    for (unsigned k = ROLES; k-- > 0 && fine;) { /* the operands before the results */
      if (s->types[k] && s->same[k] == k) {
        fine = choose(s, k, choice[k], places);
      }
    }
    for (unsigned k = 0; k < ROLES; k++) {
      places[k] = s->types[k] ? places[s->same[k]] : AT_NONE;
    }
    if (fine && is_possible(s, places)) {
      check_places(&c, places);
    }
    unsigned k = 0;
    while (k < ROLES && ++choice[k] == choices[k]) {
      choice[k++] = 0;
    }
    if (k == ROLES) {
      return;
    }
  }
}

/* ---------- pads ---------- */

static uint32_t *add_item(MachineItems *to, unsigned kind, unsigned type) {
  uint32_t *made = to->words + MI_WORDS * to->count++;
  for (uint32_t k = 0; k < MI_WORDS; k++) {
    made[k] = AT_NONE;
  }
  made[MI_KIND] = kind | type << MI_TYPE_SHIFT;
  made[MI_OFFSET] = made[MI_VALUE] = 0;
  return made;
}

/* A branch behind a K_PAD, after AT bytes of other code. It must neither cross the end
 * of a line nor end there. The pad must do nothing, and be there only if it has to. */
static int pad_is_right(uint32_t at, unsigned type, uint32_t y, uint32_t value) {
  uint32_t words[MI_WORDS * 2 * LINE];
  MachineItems items = {.words = words};
  MachineCode code;
  for (uint32_t left = at; left;) {
    uint32_t bytes = left % 2 ? 3 : 2, *move;
    move = add_item(&items, K_MOVE, bytes == 3 ? T_I64 : T_I32);
    move[MI_TO] = RAX;
    move[MI_X] = RBX;
    left -= bytes;
  }
  uint32_t pad = (uint32_t)items.count;
  add_item(&items, K_PAD, 0);
  uint32_t *branch = add_item(&items, K_BRANCH, type);
  branch[MI_TO] = pad + 2;
  branch[MI_X] = RBX;
  branch[MI_Y] = y;
  branch[MI_VALUE] = value;
  add_item(&items, K_NOTHING, 0);
  machine_rules(&items, &code);
  uint32_t start = code.sizes[pad + 1], end = code.sizes[pad + 2], needed = 0;
  if (at % LINE + (end - start) >= LINE) {
    needed = LINE - at % LINE;
  }
  int right = code.sizes[pad] == at && start == at + needed && end == code.size &&
              start / LINE == end / LINE;
  Built built = {.code = code};
  put_code(&built, &(Shape){{0}, {0}, {0}});
  for (unsigned k = 0; k < REGISTERS; k++) {
    places_before.general[k] = 0xabcd000000000000u + k * 0x0101010101u;
  }
  places_before.general[RSP] = (uint64_t)(area + FRAME);
  places_code = (uint64_t)area;
  if (sigsetjmp(stopped, 1)) {
    right = 0;
  } else {
    places_enter();
    for (unsigned k = 1; k < REGISTERS; k++) {
      right &= places_after.general[k] == places_before.general[k];
    }
  }
  release(&built);
  return right;
}

static void check_pads(void) {
  for (uint32_t at = 2; at < LINE + 2; at++) {
    if (!pad_is_right(at, T_I32, RDX, 0) || !pad_is_right(at, T_I64, RDX, 0) ||
        !pad_is_right(at, T_I64, AT_NUMBER, 5) ||
        !pad_is_right(at, T_I64, AT_NUMBER, 5000)) {
      printf("the pad after %u bytes is wrong\n", at);
      wrong++;
    }
  }
}

int main(int argc, char **argv) {
  if (argc != 4 && argc != 6) {
    zx_error("usage: machine_places FIRST COUNT SIZE [PART PARTS]");
  }
  uint64_t first = strtoull(argv[1], NULL, 10), count = strtoull(argv[2], NULL, 10);
  unsigned size = (unsigned)atoi(argv[3]);
  size_t part = argc > 4 ? (size_t)atoi(argv[4]) : 0,
         parts = argc > 4 ? (size_t)atoi(argv[5]) : 1;
  for (uint64_t k = 0; k <= count; k++) {
    for (int level = 0; level < 3; level++) {
      MachineUnit *u =
          k == count ? machine_operations() : machine_random(first + k, size);
      ziran_elf_object object;
      machine_compile(&u, 1, &(MachineOptions){.level = level, .threads = 1}, &object);
      machine_free_object(&object);
      machine_free(u);
    }
  }
  prepare();
  check_pads();
  for (size_t k = part; k < shape_count; k += parts) {
    check_shape(shapes + k);
  }
  printf(
      "%zu shapes of steps, %zu placements, %zu more that are not allowed, %zu wrong\n",
      shape_count, allowed, refused, wrong);
  return wrong != 0;
}
