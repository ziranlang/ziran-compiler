#ifndef ZIRAN_NATIVE_FAST_LOOPS_H
#define ZIRAN_NATIVE_FAST_LOOPS_H

/* The common case of a loop, written a second time without the runtime.
 *
 * A fast loop takes the registers it reads into typed variables of its own.
 * Whole numbers stay integers, an array keeps its length and the place of its
 * elements at hand, a record the place of a field and the methods of its class.
 * Nothing in the loop collects or calls anything but the small functions of
 * fast_calls.h, so all of this stays true and no value needs a root. What it makes
 * over and over takes the place of what it made before, see fast_spares.h.
 * Anything else, such as a hole, another type or a counter past 32 bits, leaves
 * at that very operation: the live registers go back to their places and the
 * body continues there. The body tries again on the next turn, and waits longer
 * each time that did not help. */
enum {
  FAST_LENGTH = 512,
  FAST_SOURCES = 32,
  FAST_FIELDS = 32,
  FAST_WAIT = 63,
  /* What an array view shows besides the kinds of typed arrays. */
  FAST_DENSE = 32,
  FAST_TEXT = 33,
  /* A field that is a method, which a call looks up. */
  FAST_METHOD = 1 << 30,
  FAST_TARGETS = METHOD_TARGETS,
  FAST_ITEMS = 33, /* Words of a literal. */
  FAST_KINDS = 3,
  FAST_LOCALS = 32, /* Local variables of a leaf that closures can capture. */
  /* What assigns: captured variables, those of modules, or a call one of those. */
  FAST_CAPTURED = 1,
  FAST_SHARED = 2,
  FAST_ANYWHERE = 4,
  FAST_NONE = UINT32_MAX
};

typedef enum {
  FAST_VALUE,  /* A tag and a payload. */
  FAST_BOOL,   /* i1 */
  FAST_NUMBER, /* double */
  FAST_WORD,   /* i32, whose Number is its unsigned pattern. */
  FAST_INT,    /* i32, whose Number is its signed value. */
  FAST_WIDE    /* i64 up to 2^53 */
} FastClass;

enum {
  WANTS_NUMBER = 1,
  WANTS_INT = 2,
  WANTS_SIGN = 4,
  WANTS_VIEW = 8,
  WANTS_EXACT = 16, /* Of an integer: a reader has no use for anything else. */
  WANTS_REST = 32   /* A reader sees what lies behind the point. */
};

/* Definitions that reach a common read. */
typedef struct {
  unsigned char cls, wants;
  unsigned char used, entry, set; /* Holds what the loop started with, or its own. */
  unsigned char number, boolean, maybe; /* What it can be, and whether to check. */
  unsigned char word, other;
  unsigned char late; /* Checked where it is read, because a call that wrote gave it. */
  unsigned char counts; /* Always a length, or counted from one. */
  unsigned char fixed;
  uint32_t defs, def;
  double low, high;
} FastWeb;

typedef struct {
  Emitter *e;
  const ForwardedCode *code;
  const CopyFlow *flow;
  const ZxFunction *f;
  FILE *out, *leaves;
  uint32_t head, end, names;
  uint32_t registers; /* Those of F, then one for each value read once. */
  const ZxInstruction *sources[FAST_SOURCES];
  uint32_t source_count;
  uint32_t *start;   /* The position of each block. */
  unsigned char *in; /* By block: 1 part of the loop, 2 where it can go next. */
  uint32_t *web;     /* Union-find over definitions. */
  FastWeb *webs;     /* By its root. */
  uint32_t *first;   /* By position: its operands in OPERAND. */
  uint32_t *operand; /* The definition each operand names. */
  uint32_t *entry;   /* The definition that reaches each block, per register. */
  uint32_t *now;     /* The definition each register holds at PC. */
  uint64_t *live;    /* The registers read after each position. */
  uint32_t *leave;   /* By position: how the body learns to resume there. */
  uint32_t safe;     /* From there to PC nothing happened that can't happen twice. */
  uint32_t *held;    /* The definition each register held at SAFE. */
  uint32_t resume[FAST_LENGTH], resumes;
  uint32_t pc;
  uint32_t fields[FAST_FIELDS], names_of[FAST_FIELDS], field_count;
  unsigned char kept[FAST_FIELDS]; /* 1 in a variable, 2 to be written back. */
  int copies[FAST_KINDS],
      copy_count; /* The kinds of arrays with blocks of their own. */
  int kind;       /* Of the blocks being written, or 0 for any. */
  int brief; /* It does no arithmetic, so its helpers need not be copied into it. */
  int changed, lines;
  int leaf;   /* The whole of a function instead, see fast_calls.h. */
  int locals; /* Of a leaf that has variables of its own that closures can capture. */
  int typed;  /* Of a function that only knows numbers, see typed_loops.h. */
  int calls, writes;
  int assigns; /* Which variables that others see it assigns, see FAST_CAPTURED. */
  unsigned char *makes; /* By position, of a leaf. */
  uint32_t *made;       /* The instance it belongs to: where the record is made. */
  uint32_t made_at[FAST_SOURCES], made_size[FAST_SOURCES], made_count;
  uint32_t spares[FAST_SOURCES], spare_count; /* What makes a value again and again, */
  unsigned char rings[FAST_SOURCES]; /* and how many it needs, see fast_spares.h. */
  uint32_t fresh;                    /* What makes the answer of a leaf, plus one. */
  uint32_t order, height, size;      /* Of what it calls, itself included. */
  uint32_t undos, undo_sizes;

  struct {
    ZxInstruction op;
    uint32_t args[2];
  } named[FAST_SOURCES]; /* The texts that name methods. */
} FastLoop;

/* What an operation has to do with making an instance of a class. */
enum {
  MAKES_NOTHING,
  MAKES_LATER, /* Does nothing itself: what comes later is enough. */
  MAKES_FIELD, /* Gives a field its first value. */
  MAKES_RECORD /* The same for the last field, or none: now there is a record. */
};

static uint32_t fast_callees(FastLoop *l, uint32_t pc, uint32_t ids[FAST_TARGETS]);
static void fast_makes(FastLoop *l, uint32_t pc, uint32_t end);
static void fast_learn_call(FastLoop *l, uint32_t pc, FastWeb *d);
static int fast_call_writes(FastLoop *l, uint32_t pc);
static int fast_leaf_assigns(const FastLoop *l, uint32_t id);
static uint32_t fast_list_method(const FastLoop *l, uint32_t pc);
static void fast_spares(FastLoop *l);
static unsigned fast_ring(const FastLoop *l, uint32_t pc);

static uint32_t fast_definition(const FastLoop *l, uint32_t pc) {
  return l->registers + 1 + pc - l->head;
}

static FastWeb *fast_web(const FastLoop *l, uint32_t def) {
  return l->webs + home_web(l->web, def);
}

static uint32_t fast_operand(const FastLoop *l, uint32_t pc, uint32_t k) {
  return l->operand[l->first[pc - l->head] + k];
}

static FastWeb *fast_at(const FastLoop *l, uint32_t pc, uint32_t k) {
  return fast_web(l, fast_operand(l, pc, k));
}

static int fast_inside(const FastLoop *l, uint32_t pc) {
  return pc < l->f->length && l->in[l->flow->block[pc]] == 1;
}

/* Where control goes after the block that ends before END. */
static uint32_t fast_targets(const ZxFunction *f, uint32_t end, uint32_t next[2]) {
  const ZxInstruction *last = f->code + end - 1;
  uint32_t count = 0;
  if (last->op == ZX_OP_JUMP || last->op == ZX_OP_BRANCH) {
    next[count++] = last->args[last->op == ZX_OP_BRANCH];
  }
  if (end < f->length && last->op != ZX_OP_JUMP && last->op != ZX_OP_RETURN &&
      last->op != ZX_OP_THROW) {
    next[count++] = end;
  }
  return count;
}

static uint32_t fast_block_end(const FastLoop *l, uint32_t pc) {
  do {
    pc++;
  } while (pc < l->f->length && !l->flow->label[pc]);
  return pc;
}

/* Whether something in the loop can assign the variable that OP reads. A leaf reads all
 * its variables when it starts, because it assigns none that it reads later. */
static int fast_moves(const FastLoop *l, const ZxInstruction *op) {
  const uint32_t *a = op->args;
  if (l->leaf || !l->assigns) {
    return 0;
  }
  if (op->op == ZX_OP_CAPTURE_GET) {
    return l->assigns & FAST_CAPTURED;
  }
  if (op->op != ZX_OP_GLOBAL_GET) {
    return 0;
  }
  if (l->assigns & FAST_ANYWHERE && !binding_target(l->e->calls, a[1], a[2])) {
    return 1;
  }
  for (uint32_t pc = l->head; l->assigns & FAST_SHARED && pc < l->end; pc++) {
    const ZxInstruction *set = l->f->code + pc;
    if (set->op == ZX_OP_GLOBAL_SET && set->args[0] == a[1] && set->args[1] == a[2] &&
        fast_inside(l, pc)) {
      return 1;
    }
  }
  return 0;
}

/* A value that nothing in the loop can change. */
static int fast_source(const FastLoop *l, const ZxInstruction *op) {
  return op->op == ZX_OP_STRING || op->op == ZX_OP_ARGUMENT ||
         ((op->op == ZX_OP_GLOBAL_GET || op->op == ZX_OP_CAPTURE_GET) &&
          !fast_moves(l, op));
}

/* From a word of 32 bits to the number it means, with or without a sign. */
static int fast_widens(const ZxInstruction *op) {
  const uint32_t *a = op->args;
  return op->op == ZX_OP_TYPED_CONVERT && (a[1] == 3 || a[1] == 4) &&
         a[2] == ZX01_I32 && a[3] == ZX01_F64;
}

static int fast_binds(const ZxInstruction *op) {
  return op->op == ZX_OP_LOCAL_GET || op->op == ZX_OP_LOCAL_SET ||
         op->op == ZX_OP_LOCAL_NEW || op->op == ZX_OP_CELL_LOCAL;
}

static int fast_calls(const ZxInstruction *op) {
  return op->op == ZX_OP_METHOD || op->op == ZX_OP_CALL || op->op == ZX_OP_DIRECT;
}

/* Whether the variable that PC assigns can be assigned. A leaf must not read it again,
 * because it reads all variables when it starts. */
static int fast_assigns(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  int capture = op->op == ZX_OP_CAPTURE_SET;
  while (l->leaf && ++pc < l->f->length) {
    const ZxInstruction *read = l->f->code + pc;
    if (read->op == (capture ? ZX_OP_CAPTURE_GET : ZX_OP_GLOBAL_GET) &&
        read->args[1] == op->args[0] && (capture || read->args[2] == op->args[1])) {
      return 0;
    }
  }
  return 1;
}

static int fast_supported(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  uint32_t ids[FAST_TARGETS];
  if (l->makes && l->makes[pc]) {
    return 1;
  }
  switch (op->op) {
  case ZX_OP_OBJECT:
  case ZX_OP_ARRAY:
    return op->count <= FAST_ITEMS;
  case ZX_OP_RETURN:
    return l->leaf;
  case ZX_OP_ARGUMENT:
    return l->leaf && a[1] < l->f->arity;
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_GLOBAL_SET:
    return fast_assigns(l, pc);
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_GET:
  case ZX_OP_CELL_LOCAL:
    return (op->op == ZX_OP_LOCAL_GET || op->op == ZX_OP_CELL_LOCAL ? a[1] : a[0]) <
               l->f->locals &&
           (!l->leaf || l->f->locals <= FAST_LOCALS);
  case ZX_OP_CELL_CAPTURE:
    return a[1] < l->f->captures;
  case ZX_OP_CLOSURE: {
    const ZxProgram *p = l->e->calls->program;
    return op->count >= 2 && op->count - 2 <= FAST_ITEMS && a[1] < p->function_count &&
           op->count - 2 == p->functions[a[1]].captures;
  }
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    return fast_list_method(l, pc) || fast_callees(l, pc, ids);
  case ZX_OP_LINE:
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_MOVE:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_NULL:
  case ZX_OP_UNDEFINED:
  case ZX_OP_STRING:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_GET:
  case ZX_OP_SET:
  case ZX_OP_TYPED_SELECT:
    return 1;
  case ZX_OP_ARITH:
    return a[1] <= 17 && a[1] != 5;
  case ZX_OP_UNARY:
    return a[1] <= 3;
  case ZX_OP_TYPED_UNBOX:
    return a[1] == ZX01_F64 || a[1] == ZX01_BOOL;
  case ZX_OP_TYPED:
    return a[1] == ZX01_F64 && ZX01_FLOAT_UNARY(a[2]);
  case ZX_OP_TYPED_CONVERT:
    return fast_widens(op) || (a[2] == ZX01_F64 && a[3] == ZX01_I32 && a[1] == 10);
  case ZX_OP_I32:
    return a[1] == ZX01_CONVERT ? a[2] == 3 || a[2] == 4
           : a[1] == ZX01_COMPARE
               ? a[2] <= 9
               : a[1] == ZX01_ADD || a[1] == ZX01_SUB || a[1] == ZX01_MUL ||
                     a[1] == ZX01_BAND || a[1] == ZX01_BOR || a[1] == ZX01_XOR ||
                     a[1] == ZX01_SHL || a[1] == ZX01_LSHR || a[1] == ZX01_ASHR ||
                     a[1] == ZX01_NEG;
  }
  return 0;
}

/* Whether every operation from PC to END has a fast form. */
static int fast_able(FastLoop *l, uint32_t pc, uint32_t end) {
  if (l->makes) {
    fast_makes(l, pc, end);
  }
  while (pc < end && fast_supported(l, pc)) {
    pc++;
  }
  return pc == end;
}

/* The variables that PC assigns where others see them. */
static int fast_assigned(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t ids[FAST_TARGETS];
  int assigns = op->op == ZX_OP_CAPTURE_SET  ? FAST_CAPTURED
                : op->op == ZX_OP_GLOBAL_SET ? FAST_SHARED
                                             : 0;
  if (!fast_calls(op) || (l->makes && l->makes[pc])) {
    return assigns;
  }
  for (uint32_t n = fast_callees(l, pc, ids); n--;) {
    assigns |= fast_leaf_assigns(l, ids[n]);
  }
  return assigns;
}

/* Find the blocks from which the loop's head is reached again. A block with an
 * operation that needs the runner lies outside. */
static int fast_body(FastLoop *l) {
  const ZxFunction *f = l->f;
  const CopyFlow *flow = l->flow;
  l->end = 0;
  for (uint32_t pc = l->head; pc < f->length && pc - l->head < FAST_LENGTH; pc++) {
    const ZxInstruction *op = f->code + pc;
    if ((op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) &&
        op->args[op->op == ZX_OP_BRANCH] == l->head) {
      l->end = pc + 1;
    }
  }
  if (!l->end) {
    return 0;
  }
  uint32_t next[2];
  unsigned char *able = calloc(flow->count, 1);
  if (!able) {
    zx_error("out of memory");
  }
  for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
    able[flow->block[pc]] = (unsigned char)fast_able(l, pc, fast_block_end(l, pc));
  }
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
      uint32_t count = fast_targets(f, fast_block_end(l, pc), next);
      unsigned char *in = l->in + flow->block[pc];
      while (count-- && !*in && able[flow->block[pc]]) {
        *in =
            next[count] == l->head || (next[count] > l->head && next[count] < l->end &&
                                       l->in[flow->block[next[count]]]);
        again |= *in;
      }
    }
  }
  free(able);
  if (!l->in[flow->block[l->head]]) {
    return 0;
  }
  int elements = l->typed;
  for (uint32_t pc = 0; pc < f->length; pc = fast_block_end(l, pc)) {
    uint32_t end = fast_block_end(l, pc);
    if (l->in[flow->block[pc]] == 1) {
      for (uint32_t i = pc; i < end; i++) {
        const ZxInstruction *op = f->code + i;
        elements |= op->op == ZX_OP_GET || op->op == ZX_OP_SET ||
                    op->op == ZX_OP_GLOBAL_SET || op->op == ZX_OP_CAPTURE_SET ||
                    fast_binds(op) || fast_calls(op);
        l->calls |= fast_calls(op);
        l->lines |= op->op == ZX_OP_LINE;
        l->assigns |= fast_assigned(l, i);
      }
    }
  }
  return elements;
}

static int fast_sources(FastLoop *l) {
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    const ZxInstruction *op = l->f->code + pc;
    uint32_t n = 0;
    if (fast_inside(l, pc) && op->op == ZX_OP_METHOD) {
      l->named[l->source_count].args[1] = op->args[2];
      l->named[l->source_count].op = (ZxInstruction){
          .op = ZX_OP_STRING, .count = 2, .args = l->named[l->source_count].args};
      op = &l->named[l->source_count].op;
    } else if (!fast_inside(l, pc) || !fast_source(l, op)) {
      continue;
    }
    while (n < l->source_count && (l->sources[n]->op != op->op ||
                                   memcmp(l->sources[n]->args + 1, op->args + 1,
                                          (op->count - 1) * sizeof *op->args))) {
      n++;
    }
    if (n + 1 == FAST_SOURCES) {
      return 0;
    }
    if (n == l->source_count) {
      l->sources[l->source_count++] = op;
    }
    l->first[pc - l->head] = n; /* Until its operands have a place. */
  }
  return 1;
}

static void fast_step(FastLoop *l, uint32_t pc, uint32_t *now) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  if (!op->count || (op->op == ZX_OP_MOVE && a[0] == a[1])) {
    return;
  }
  uint32_t *operand = l->operand + l->first[pc - l->head];
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS) {
      operand[k] = now[a[k]];
    }
  }
  if (copy_operand(op, 0) & OPERAND_WRITES) {
    operand[0] = now[a[0]] = fast_definition(l, pc);
  }
}

/* Give every operand its definition, and find which definitions belong
 * together. Where the loop goes next is a read of all that is live there. */
static void fast_webs(FastLoop *l, uint32_t *work) {
  const ZxFunction *f = l->f;
  const CopyFlow *flow = l->flow;
  uint32_t count = 0, head = flow->block[l->head];
  unsigned char *reached = calloc(flow->count, 1);
  if (!reached) {
    zx_error("out of memory");
  }
  for (uint32_t r = 0; r < l->registers; r++) {
    l->entry[(size_t)head * l->registers + r] = r + 1;
  }
  reached[head] = 1;
  work[count++] = head;
  while (count) {
    uint32_t b = work[--count], pc = l->start[b];
    memcpy(l->now, l->entry + (size_t)b * l->registers, l->registers * sizeof *l->now);
    uint32_t end = fast_block_end(l, pc), next[2];
    while (pc < end) {
      fast_step(l, pc++, l->now);
    }
    uint32_t targets = fast_targets(f, end, next);
    while (targets--) {
      uint32_t to = flow->block[next[targets]];
      uint32_t *entry = l->entry + (size_t)to * l->registers;
      const uint64_t *live = flow->entry + (size_t)to * flow->width;
      for (uint32_t r = 0; r < l->registers; r++) {
        if (r < f->registers && !copy_live(live, r)) {
          continue;
        }
        if (reached[to]) {
          home_join(l->web, entry[r], l->now[r]);
        } else {
          entry[r] = l->now[r];
        }
      }
      if (!reached[to]) {
        reached[to] = 1;
        if (l->in[to] == 1) {
          work[count++] = to;
        } else {
          l->in[to] = 2;
        }
      }
    }
  }
  /* Only another way into the loop leads to the rest. */
  for (uint32_t b = 0; b < flow->count; b++) {
    if (!reached[b]) {
      l->in[b] = 0;
    }
  }
  free(reached);
}

/* The registers read from each position on. */
static void fast_liveness(FastLoop *l) {
  const CopyFlow *flow = l->flow;
  uint64_t *live = malloc(flow->width * sizeof *live);
  if (!live) {
    zx_error("out of memory");
  }
  for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
    uint32_t end = fast_block_end(l, pc);
    copy_exit(flow, end, live);
    for (uint32_t i = end; i-- > pc;) {
      copy_step(l->f, l->f->code + i, live);
      memcpy(l->live + (size_t)(i - l->head) * flow->width, live,
             flow->width * sizeof *live);
    }
  }
  free(live);
}

static void fast_limit(FastLoop *l, FastWeb *w, int number, int boolean, int maybe) {
  l->changed |=
      (w->number && !number) || (w->boolean && !boolean) || (maybe && !w->maybe);
  w->number &= (unsigned char)number;
  w->boolean &= (unsigned char)boolean;
  w->maybe |= (unsigned char)maybe;
}

static void fast_want(FastLoop *l, FastWeb *w, unsigned wants) {
  l->changed |= (wants & ~w->wants) != 0;
  w->wants |= (unsigned char)wants;
}

/* The operands a result may simply take over: from FIRST to LAST. */
static int fast_copies(const FastLoop *l, const ZxInstruction *op, uint32_t *first,
                       uint32_t *last) {
  *first = *last = 1;
  switch (op->op) {
  case ZX_OP_MOVE:
    return op->args[0] != op->args[1];
  case ZX_OP_STRING:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_ARGUMENT:
    return fast_source(l, op);
  case ZX_OP_TYPED_SELECT:
    *first = 2;
    *last = 3;
    return 1;
  case ZX_OP_UNARY:
    *first = *last = 2;
    return op->args[1] == 2;
  case ZX_OP_TYPED_UNBOX:
    *first = *last = 2;
    return 1;
  }
  return 0;
}

/* The text constant an operand always holds, plus one. */
static uint32_t fast_text(const FastLoop *l, uint32_t pc, uint32_t k) {
  uint32_t def = fast_operand(l, pc, k);
  if (def <= l->registers) {
    return 0;
  }
  uint32_t at = def - l->registers - 1 + l->head;
  const FastWeb *w = fast_web(l, def);
  if (l->f->code[at].op != ZX_OP_STRING ||
      !((w->defs == 1 && !w->entry) ||
        (at < pc && l->flow->block[at] == l->flow->block[pc]))) {
    return 0;
  }
  return l->f->code[at].args[1] + 1;
}

/* The number constant an operand always holds. */
static int fast_constant(const FastLoop *l, uint32_t pc, uint32_t k, double *value) {
  uint32_t def = fast_operand(l, pc, k);
  if (def <= l->registers) {
    return 0;
  }
  uint32_t at = def - l->registers - 1 + l->head;
  const ZxInstruction *op = l->f->code + at;
  const FastWeb *w = fast_web(l, def);
  if (op->op != ZX_OP_NUMBER ||
      !((w->defs == 1 && !w->entry) ||
        (at < pc && l->flow->block[at] == l->flow->block[pc]))) {
    return 0;
  }
  uint64_t bits = ((uint64_t)op->args[2] << 32) | op->args[1];
  memcpy(value, &bits, sizeof bits);
  return 1;
}

/* The positive whole number that an operation divides by, or 0. */
static double fast_divides(const FastLoop *l, uint32_t pc) {
  double c;
  return fast_constant(l, pc, 3, &c) && c >= 1 && c <= INT32_MAX && trunc(c) == c ? c
                                                                                  : 0;
}

static int fast_whole_class(const FastWeb *w) {
  return w->cls == FAST_INT || w->cls == FAST_WIDE;
}

/* The division by a positive whole number whose result PC rounds, if what it
 * divides is still there, or FAST_NONE. */
static uint32_t fast_quotient(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *code = l->f->code;
  uint32_t way = code[pc].args[2], def = fast_operand(l, pc, 3);
  if (def <= l->registers ||
      (way != ZX01_FLOOR && way != ZX01_CEIL && way != ZX01_TRUNC)) {
    return FAST_NONE;
  }
  uint32_t from = def - l->registers - 1 + l->head;
  if (from >= pc || l->flow->block[from] != l->flow->block[pc] ||
      code[from].op != ZX_OP_ARITH || code[from].args[1] != 3 ||
      !fast_divides(l, from)) {
    return FAST_NONE;
  }
  for (uint32_t i = from; i < pc; i++) {
    if (code[i].count && copy_operand(code + i, 0) & OPERAND_WRITES &&
        !(code[i].op == ZX_OP_MOVE && code[i].args[0] == code[i].args[1]) &&
        fast_at(l, i, 0) == fast_at(l, from, 2)) {
      return FAST_NONE;
    }
  }
  return from;
}

/* Between which numbers the rounded quotient lies. */
static void fast_quotients(const FastLoop *l, uint32_t pc, uint32_t from, double *low,
                           double *high) {
  double c = fast_divides(l, from);
  const FastWeb *x = fast_at(l, from, 2);
  uint32_t way = l->f->code[pc].args[2];
  *low = x->low / c;
  *high = x->high / c;
  *low = way == ZX01_FLOOR ? floor(*low) : way == ZX01_CEIL ? ceil(*low) : trunc(*low);
  *high = way == ZX01_FLOOR  ? floor(*high)
          : way == ZX01_CEIL ? ceil(*high)
                             : trunc(*high);
}

static int fast_names(const FastLoop *l, uint32_t text, const char *name) {
  return native_name(l->e->calls->program, text - 1, name);
}

/* Learn what every definition can be and what its readers need. */
static void fast_learn(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  FastWeb *d = op->count && copy_operand(op, 0) & OPERAND_WRITES &&
                       !(op->op == ZX_OP_MOVE && a[0] == a[1])
                   ? fast_at(l, pc, 0)
                   : NULL;
  uint32_t first, last;
  int copies = d && fast_copies(l, op, &first, &last);
  if (copies && op->op != ZX_OP_TYPED_UNBOX && op->op != ZX_OP_UNARY) {
    for (uint32_t k = first; k <= last; k++) {
      FastWeb *s = fast_at(l, pc, k);
      fast_limit(l, d, s->number, s->boolean, s->maybe);
      fast_want(l, s, d->wants);
      if (s->late && !d->late) {
        l->changed = d->late = 1;
      }
      if (s->word != d->word || s->other != d->other) {
        l->changed = 1;
        s->word = d->word |= s->word;
        s->other = d->other |= s->other;
      }
    }
    return;
  }
  unsigned all = 0; /* What every number it reads must be. */
  if (l->makes && l->makes[pc]) {
    if (d) {
      fast_limit(l, d, 0, 0, 0);
    }
    if (l->makes[pc] >= MAKES_FIELD && op->op == ZX_OP_SET) {
      fast_at(l, pc, 2)->other = 1;
      fast_want(l, fast_at(l, pc, 2), WANTS_REST);
    }
    return;
  }
  switch (op->op) {
  case ZX_OP_OBJECT:
  case ZX_OP_ARRAY:
  case ZX_OP_CLOSURE:
  case ZX_OP_CELL_LOCAL:
  case ZX_OP_CELL_CAPTURE:
    fast_limit(l, d, 0, 0, 0);
    break;
  case ZX_OP_LOCAL_GET:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
    fast_limit(l, d, 1, 0, 1);
    break;
  case ZX_OP_NUMBER:
    fast_limit(l, d, 1, 0, 0);
    return;
  case ZX_OP_BOOLEAN:
    fast_limit(l, d, 0, 1, 0);
    return;
  case ZX_OP_NULL:
  case ZX_OP_UNDEFINED:
    fast_limit(l, d, 0, 0, 0);
    return;
  case ZX_OP_GET:
    fast_limit(l, d, 1, 0, 1);
    d->other = 1;
    if (!fast_text(l, pc, 2)) {
      fast_want(l, fast_at(l, pc, 1), WANTS_VIEW);
      fast_want(l, fast_at(l, pc, 2), WANTS_NUMBER | WANTS_INT | WANTS_EXACT);
    } else if (fast_names(l, fast_text(l, pc, 2), "length")) {
      fast_want(l, fast_at(l, pc, 1), WANTS_VIEW);
    }
    break;
  case ZX_OP_SET:
    if (!fast_text(l, pc, 1)) {
      fast_want(l, fast_at(l, pc, 0), WANTS_VIEW);
      fast_want(l, fast_at(l, pc, 1), WANTS_NUMBER | WANTS_INT | WANTS_EXACT);
    }
    break;
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    fast_learn_call(l, pc, d);
    break;
  case ZX_OP_RETURN:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_LOCAL_SET:
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_GLOBAL_SET: {
    FastWeb *s = fast_at(l, pc, op->count - 1);
    s->other = 1;
    fast_want(l, s, WANTS_REST);
    return;
  }
  case ZX_OP_BRANCH:
    fast_want(l, fast_at(l, pc, 0), WANTS_REST);
    return;
  case ZX_OP_TYPED_UNBOX:
    fast_limit(l, d, a[1] == ZX01_F64, a[1] == ZX01_BOOL, 0);
    if (a[1] == ZX01_F64) {
      fast_want(l, fast_at(l, pc, 2), WANTS_NUMBER | (d->wants & WANTS_INT));
    }
    break;
  case ZX_OP_TYPED: {
    uint32_t from = l->typed ? fast_quotient(l, pc) : FAST_NONE;
    if (from != FAST_NONE) {
      fast_want(l, fast_at(l, from, 2), WANTS_NUMBER | WANTS_INT);
    }
    fast_limit(l, d, 1, 0, 0);
    all = WANTS_NUMBER;
    break;
  }
  case ZX_OP_TYPED_CONVERT:
    fast_limit(l, d, 1, 0, 0);
    if (fast_widens(op)) {
      fast_want(l, fast_at(l, pc, 4), WANTS_NUMBER);
      fast_at(l, pc, 4)->word = 1;
      d->other = 1;
      return;
    }
    fast_want(l, fast_at(l, pc, 4), WANTS_NUMBER | WANTS_INT);
    fast_at(l, pc, 4)->other = 1;
    d->word = 1;
    return;
  case ZX_OP_I32:
    if (a[1] == ZX01_COMPARE) {
      fast_limit(l, d, 0, 1, 0);
    } else {
      fast_limit(l, d, 1, 0, 0);
      *(a[1] == ZX01_CONVERT ? &d->other : &d->word) = 1;
    }
    for (uint32_t k = 3; k < op->count; k++) {
      if (copy_operand(op, k) & OPERAND_READS) {
        fast_want(l, fast_at(l, pc, k), WANTS_NUMBER | WANTS_REST);
        fast_at(l, pc, k)->word = 1;
      }
    }
    return;
  case ZX_OP_UNARY:
    fast_limit(l, d, a[1] != 0, a[1] == 0, 0);
    all = !a[1] ? 0 : a[1] == 3 ? WANTS_NUMBER | WANTS_INT : WANTS_NUMBER;
    all |= a[1] ? d->wants & WANTS_INT : 0;
    break;
  case ZX_OP_ARITH:
    fast_limit(l, d, a[1] < 6 || a[1] > 11, a[1] >= 6 && a[1] <= 11, 0);
    all = a[1] >= 12               ? WANTS_NUMBER | WANTS_INT
          : a[1] == 6 || a[1] == 7 ? 0
                                   : WANTS_NUMBER;
    all |= a[1] <= 4 && (a[1] != 3 || l->typed || d->wants & WANTS_EXACT)
               ? d->wants & WANTS_INT
               : 0;
    all |= a[1] < 2 ? d->wants & WANTS_EXACT : 0;
    if (a[1] >= 8 && a[1] <= 11 && l->leaf && fast_at(l, pc, 2)->maybe &&
        fast_at(l, pc, 3)->maybe) {
      all = 0; /* They may as well be texts. */
    }
    if (a[1] == 4 && l->typed && fast_divides(l, pc) != 1) {
      all |= WANTS_INT | WANTS_EXACT;
    }
    break;
  default:
    return;
  }
  if (d) {
    d->other = 1;
  }
  all |= op->op == ZX_OP_ARITH && a[1] >= 12 ? 0 : WANTS_REST;
  for (uint32_t k = 0; k < op->count; k++) {
    if (copy_operand(op, k) & OPERAND_READS) {
      fast_want(l, fast_at(l, pc, k), all);
      fast_at(l, pc, k)->other = 1;
    }
  }
}

static int fast_number_class(const FastWeb *w) {
  return w->cls >= FAST_NUMBER;
}

/* Whether an operation on numbers can read it. */
static int fast_countable(const FastWeb *w) {
  return w->cls >= FAST_NUMBER || (w->cls == FAST_VALUE && w->late);
}

/* Whether PC gives the length of an array or a text, or counts on from one. */
static int fast_counts(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  double c;
  switch (op->op) {
  case ZX_OP_MOVE:
    return op->args[0] != op->args[1] && fast_at(l, pc, 1)->counts;
  case ZX_OP_GET: {
    uint32_t text = fast_text(l, pc, 2);
    return text && fast_names(l, text, "length");
  }
  case ZX_OP_ARITH:
    return op->args[1] < 2 && fast_at(l, pc, 2)->counts &&
           (fast_constant(l, pc, 3, &c) ? fabs(c) <= INT32_MAX && trunc(c) == c
                                        : fast_at(l, pc, 3)->counts);
  }
  return 0;
}

/* A length is a whole number whoever reads it, so keep it as an integer. */
static void fast_lengths(FastLoop *l) {
  uint32_t again;
  do {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      if (fast_inside(l, pc) && op->count && copy_operand(op, 0) & OPERAND_WRITES) {
        FastWeb *d = fast_at(l, pc, 0);
        if (d->defs == 1 && !d->entry && !d->counts && fast_counts(l, pc)) {
          d->counts = again = 1;
          d->wants |= WANTS_INT;
        }
      }
    }
  } while (again);
}

/* Whether the operation can work with integers alone, and between which its
 * result then lies. Reads from memory are taken for integers where a reader
 * needs one, and checked. */
static int fast_whole(FastLoop *l, uint32_t pc, double *low, double *high) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  double c;
  uint32_t first, last;
  *low = INT32_MIN;
  *high = INT32_MAX;
  if (fast_copies(l, op, &first, &last)) {
    const FastWeb *x = fast_at(l, pc, first), *y = fast_at(l, pc, last);
    *low = fmin(x->low, y->low);
    *high = fmax(x->high, y->high);
    return fast_whole_class(x) && fast_whole_class(y);
  }
  switch (op->op) {
  case ZX_OP_NUMBER: {
    uint64_t bits = ((uint64_t)a[2] << 32) | a[1];
    memcpy(&c, &bits, sizeof c);
    *low = *high = c;
    return c >= INT32_MIN && c <= INT32_MAX && trunc(c) == c && !(!c && signbit(c));
  }
  case ZX_OP_GET:
    *low = fast_at(l, pc, 0)->counts ? 0 : INT32_MIN;
    return 1;
  case ZX_OP_LOCAL_GET:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_CAPTURE_GET:
    return 1;
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT:
    return !fast_call_writes(l, pc);
  case ZX_OP_TYPED: {
    uint32_t from = fast_quotient(l, pc);
    if (from != FAST_NONE && fast_whole_class(fast_at(l, from, 2))) {
      fast_quotients(l, pc, from, low, high);
    }
    return a[2] != ZX01_SQRT;
  }
  case ZX_OP_TYPED_CONVERT:
    if (fast_widens(op) && a[1] == 4) {
      *low = 0;
      *high = UINT32_MAX;
    }
    return fast_widens(op);
  case ZX_OP_I32:
    if (a[1] == ZX01_CONVERT && a[2] == 4) {
      *low = 0;
      *high = UINT32_MAX;
    }
    return a[1] == ZX01_CONVERT;
  case ZX_OP_UNARY: {
    const FastWeb *x = fast_at(l, pc, 2);
    if (a[1] == 1) {
      *low = -x->high;
      *high = -x->low;
    }
    return a[1] == 3 || fast_whole_class(x);
  }
  case ZX_OP_ARITH: {
    const FastWeb *x = fast_at(l, pc, 2), *y = fast_at(l, pc, 3);
    int whole = fast_whole_class(x) && fast_whole_class(y);
    switch (a[1]) {
    case 0:
      *low = x->low + y->low;
      *high = x->high + y->high;
      return whole;
    case 1:
      *low = x->low - y->high;
      *high = x->high - y->low;
      return whole;
    case 2: {
      double p[] = {x->low * y->low, x->low * y->high, x->high * y->low,
                    x->high * y->high};
      *low = fmin(fmin(p[0], p[1]), fmin(p[2], p[3]));
      *high = fmax(fmax(p[0], p[1]), fmax(p[2], p[3]));
      return whole;
    }
    case 3: {
      /* What a reader with 32 bits needs of it, or all if nothing is left over. */
      unsigned wants = fast_at(l, pc, 0)->wants;
      c = fast_divides(l, pc);
      *low = trunc(x->low / c);
      *high = trunc(x->high / c);
      return whole && c && (wants & WANTS_EXACT || !(wants & WANTS_REST));
    }
    case 4: {
      double most = fmax(fabs(y->low), fabs(y->high)) - 1;
      *low = x->low < 0 ? fmax(-most, x->low) : 0;
      *high = x->high > 0 ? fmin(most, x->high) : 0;
      return whole && most >= 0;
    }
    case 12:
      for (uint32_t k = 2; k <= 3; k++) {
        if (fast_constant(l, pc, k, &c) && c >= 0 && c <= INT32_MAX && trunc(c) == c) {
          *low = 0;
          *high = c;
        }
      }
      return 1;
    case 17:
      *low = 0;
      *high = UINT32_MAX;
      if (fast_constant(l, pc, 3, &c) && c >= 0 && c <= 31 && trunc(c) == c) {
        *high = (double)(UINT32_MAX >> (unsigned)c);
      }
      return 1;
    }
    return a[1] >= 12;
  }
  }
  return 0;
}

static const double fast_exact = 9007199254740992.0;

/* Demote what can't be an integer, then see which need no more than 32 bits
 * and which stay exact in 64 without a check. */
static void fast_integers(FastLoop *l, uint32_t count) {
  double low, high;
  do {
    l->changed = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      if (!fast_inside(l, pc) || !op->count ||
          !(copy_operand(op, 0) & OPERAND_WRITES) ||
          (op->op == ZX_OP_MOVE && op->args[0] == op->args[1])) {
        continue;
      }
      FastWeb *d = fast_at(l, pc, 0);
      if (d->cls == FAST_INT && !fast_whole(l, pc, &low, &high)) {
        d->cls = FAST_NUMBER;
        l->changed = 1;
      }
    }
  } while (l->changed);
  double *range = malloc(2 * (size_t)count * sizeof *range);
  if (!range) {
    zx_error("out of memory");
  }
  for (uint32_t pass = 0, again = 1; again; pass++) {
    again = 0;
    for (uint32_t i = 0; i < count; i++) {
      range[2 * i] = l->webs[i].entry ? INT32_MIN : INFINITY;
      range[2 * i + 1] = l->webs[i].entry ? INT32_MAX : -INFINITY;
    }
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      if (!fast_inside(l, pc) || !op->count ||
          !(copy_operand(op, 0) & OPERAND_WRITES) ||
          (op->op == ZX_OP_MOVE && op->args[0] == op->args[1]) ||
          !fast_whole_class(fast_at(l, pc, 0))) {
        continue;
      }
      fast_whole(l, pc, &low, &high);
      double *r = range + 2 * (fast_at(l, pc, 0) - l->webs);
      r[0] = fmin(r[0], low);
      r[1] = fmax(r[1], high);
    }
    for (uint32_t i = 0; i < count; i++) {
      FastWeb *w = l->webs + i;
      double *r = range + 2 * i;
      if (!fast_whole_class(w) || w->fixed || !(r[0] <= r[1])) {
        continue;
      }
      int cls = FAST_INT;
      if (r[0] < INT32_MIN || r[1] > INT32_MAX) {
        cls = FAST_WIDE;
        if (r[0] < -fast_exact || r[1] > fast_exact || w->entry) {
          w->fixed = 1;
        }
      }
      if (w->cls != cls || w->low != r[0] || w->high != r[1]) {
        w->fixed |= pass >= 8;
        again = 1;
      }
      if (w->fixed) {
        cls = FAST_INT;
        r[0] = INT32_MIN;
        r[1] = INT32_MAX;
      }
      w->cls = (unsigned char)cls;
      w->low = r[0];
      w->high = r[1];
    }
  }
  free(range);
}

/* What the function reads after the loop, it may read all of. */
static void fast_shown(FastLoop *l, unsigned wants) {
  for (uint32_t b = 0; b < l->flow->count; b++) {
    for (uint32_t r = 0; l->in[b] == 2 && r < l->f->registers; r++) {
      if (copy_live(l->flow->entry + (size_t)b * l->flow->width, r)) {
        fast_web(l, l->entry[(size_t)b * l->registers + r])->wants |=
            (unsigned char)wants;
      }
    }
  }
}

/* An integer has no negative zero. Find where a reader could tell. */
static void fast_signs(FastLoop *l) {
  fast_shown(l, WANTS_SIGN);
  do {
    l->changed = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      if (!fast_inside(l, pc) || (op->op == ZX_OP_MOVE && op->args[0] == op->args[1])) {
        continue;
      }
      for (uint32_t k = 0; k < op->count; k++) {
        if (!(copy_operand(op, k) & OPERAND_READS)) {
          continue;
        }
        unsigned wants = WANTS_SIGN;
        if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_I32 ||
            op->op == ZX_OP_TYPED_CONVERT ||
            (op->op == ZX_OP_ARITH && op->args[1] >= 6) ||
            (op->op == ZX_OP_UNARY && op->args[1] % 3 == 0) ||
            (op->op == ZX_OP_GET && k == 2) || (op->op == ZX_OP_SET && k == 1)) {
          wants = 0;
        } else if (copy_operand(op, 0) & OPERAND_WRITES &&
                   fast_whole_class(fast_at(l, pc, 0))) {
          wants = fast_at(l, pc, 0)->wants & WANTS_SIGN;
        }
        fast_want(l, fast_at(l, pc, k), wants);
      }
    }
  } while (l->changed);
}

/* The number of the place that a record's field has in the loop. */
static uint32_t fast_field(FastLoop *l, const FastWeb *w, uint32_t text, int add) {
  uint32_t web = (uint32_t)(w - l->webs), n = 0;
  while (n < l->field_count && (l->fields[n] != web || l->names_of[n] != text)) {
    n++;
  }
  if (n < l->field_count) {
    return n;
  }
  if (!add || n == FAST_FIELDS) {
    return FAST_NONE;
  }
  l->fields[n] = web;
  l->names_of[n] = text;
  l->field_count++;
  l->changed = 1;
  return n;
}

/* The one definition an operation only copies, or 0. */
static uint32_t fast_copied(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  return (op->op == ZX_OP_MOVE && op->args[0] != op->args[1]) || fast_source(l, op)
             ? fast_operand(l, pc, 1)
             : 0;
}

/* Whether every operand has a class its operation can work with. */
static int fast_fits(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  const uint32_t *a = op->args;
  if (l->makes && l->makes[pc]) {
    return 1;
  }
  switch (op->op) {
  case ZX_OP_GET:
  case ZX_OP_SET: {
    uint32_t base = op->op == ZX_OP_GET, text = fast_text(l, pc, base + 1);
    if (fast_at(l, pc, base)->cls != FAST_VALUE) {
      return 0;
    }
    if (!text) {
      return fast_countable(fast_at(l, pc, base + 1));
    }
    if (op->op == ZX_OP_GET && fast_names(l, text, "length")) {
      return 1;
    }
    if (fast_names(l, text, "length") || fast_names(l, text, "__proto__")) {
      return 0;
    }
    return fast_field(l, fast_at(l, pc, base), text, 1) != FAST_NONE;
  }
  case ZX_OP_METHOD:
    if (fast_list_method(l, pc)) {
      return fast_at(l, pc, 1)->cls == FAST_VALUE;
    }
    return fast_at(l, pc, 1)->cls == FAST_VALUE &&
           fast_field(l, fast_at(l, pc, 1), (a[2] + 1) | FAST_METHOD, 1) != FAST_NONE;
  case ZX_OP_CALL:
    return fast_at(l, pc, 1)->cls == FAST_VALUE;
  case ZX_OP_TYPED_SELECT:
    return fast_at(l, pc, 1)->cls <= FAST_BOOL;
  case ZX_OP_TYPED_UNBOX: {
    const FastWeb *s = fast_at(l, pc, 2);
    return a[1] == ZX01_F64 ? fast_countable(s) : s->cls <= FAST_BOOL;
  }
  case ZX_OP_ARITH: {
    const FastWeb *x = fast_at(l, pc, 2), *y = fast_at(l, pc, 3);
    if (a[1] == 6 || a[1] == 7 || (l->leaf && a[1] >= 8 && a[1] <= 11)) {
      return fast_number_class(x) == fast_number_class(y) || x->cls == FAST_VALUE ||
             y->cls == FAST_VALUE;
    }
    return fast_countable(x) && fast_countable(y);
  }
  case ZX_OP_UNARY:
    return !a[1] || fast_countable(fast_at(l, pc, 2));
  case ZX_OP_TYPED:
    return fast_countable(fast_at(l, pc, 3));
  case ZX_OP_TYPED_CONVERT:
    return fast_countable(fast_at(l, pc, 4));
  case ZX_OP_I32:
    return fast_countable(fast_at(l, pc, 3)) &&
           (!(copy_operand(op, 4) & OPERAND_READS) || a[1] == ZX01_CONVERT ||
            a[1] == ZX01_NEG || fast_countable(fast_at(l, pc, 4)));
  }
  return 1;
}

static int fast_classes(FastLoop *l, uint32_t count) {
  const RegFact *facts = l->e->facts;
  for (uint32_t i = 0; i < count; i++) {
    l->webs[i] = (FastWeb){.number = 1, .boolean = 1};
  }
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    const ZxInstruction *op = l->f->code + pc;
    if (!fast_inside(l, pc) || (op->op == ZX_OP_MOVE && op->args[0] == op->args[1])) {
      continue;
    }
    if (fast_source(l, op) || op->op == ZX_OP_METHOD) {
      fast_at(l, pc, fast_source(l, op) ? 1 : 2)->used = 1;
    }
    for (uint32_t k = 0; k < op->count; k++) {
      int use = copy_operand(op, k);
      if (!use) {
        continue;
      }
      FastWeb *w = fast_at(l, pc, k);
      w->used = 1;
      if (use & OPERAND_WRITES) {
        w->set = 1;
        w->defs++;
        w->def = pc;
      }
    }
  }
  for (uint32_t r = 0; r < l->registers; r++) {
    FastWeb *w = fast_web(l, r + 1);
    if (!w->used) {
      continue;
    }
    w->entry = 1;
    if (r >= l->f->registers) {
      const ZxInstruction *op = l->sources[r - l->f->registers];
      unsigned type = op->op == ZX_OP_ARGUMENT ? l->f->parameters[op->args[1]]
                      : op->op == ZX_OP_STRING ? ZX_STRING
                                               : 255;
      fast_limit(l, w, type == 255 || type == ZX_NUMBER, type == ZX_BOOLEAN,
                 type == 255);
      w->other = 1;
      continue;
    }
    RegFact fact = l->leaf ? (RegFact){.known = 1, .tag = ZX_VOID} : facts[r];
    fast_limit(l, w, !fact.known || fact.tag == ZX_NUMBER,
               fact.known && fact.tag == ZX_BOOLEAN, !fact.known);
  }
  fast_shown(l, WANTS_REST);
  do {
    l->changed = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      if (fast_inside(l, pc)) {
        fast_learn(l, pc);
      }
    }
  } while (l->changed);
  fast_lengths(l);
  for (uint32_t i = 0; i < count; i++) {
    FastWeb *w = l->webs + i;
    if (!w->used) {
      continue;
    }
    if (w->number && w->boolean) {
      return 0;
    }
    w->low = INT32_MIN;
    w->high = INT32_MAX;
    w->cls = w->boolean                                               ? FAST_BOOL
             : !w->number || (w->maybe && !(w->wants & WANTS_NUMBER)) ? FAST_VALUE
             : w->word && !w->other                                   ? FAST_WORD
             : w->wants & WANTS_INT                                   ? FAST_INT
                                                                      : FAST_NUMBER;
  }
  fast_integers(l, count);
  fast_signs(l);
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    if (fast_inside(l, pc) && !fast_fits(l, pc)) {
      return 0;
    }
  }
  /* What is copied hands on the places of its fields. */
  do {
    l->changed = 0;
    for (uint32_t pc = l->head; pc < l->end; pc++) {
      uint32_t from = fast_inside(l, pc) ? fast_copied(l, pc) : 0;
      for (uint32_t n = 0; from && n < l->field_count; n++) {
        if (l->webs + l->fields[n] == fast_at(l, pc, 0) &&
            fast_field(l, fast_web(l, from), l->names_of[n], 1) == FAST_NONE) {
          return 0;
        }
      }
    }
  } while (l->changed);
  return 1;
}

/* The variable that W always is a copy of. */
static const FastWeb *fast_origin(const FastLoop *l, const FastWeb *w) {
  while (w->defs == 1 && !w->entry && fast_copied(l, w->def)) {
    w = fast_web(l, fast_copied(l, w->def));
  }
  return w;
}

/* Mark the operations that every turn reaches unless it leaves. */
static void fast_always(const FastLoop *l, unsigned char *always) {
  uint32_t pc = l->head, next[2];
  while (!always[pc - l->head]) {
    uint32_t end = fast_block_end(l, pc), to = FAST_NONE;
    memset(always + pc - l->head, 1, end - pc);
    for (uint32_t n = fast_targets(l->f, end, next); n--;) {
      if (fast_inside(l, next[n]) && next[n] >= l->head && next[n] < l->end) {
        to = to == FAST_NONE ? next[n] : l->head;
      }
    }
    pc = to == FAST_NONE ? l->head : to;
  }
}

/* The number of the field that the member operation at PC reaches, as its record is
 * known outside the loop. */
static uint32_t fast_outer(FastLoop *l, uint32_t pc) {
  int read = l->f->code[pc].op == ZX_OP_GET;
  uint32_t text = fast_text(l, pc, read ? 2 : 1);
  return text ? fast_field(l, fast_origin(l, fast_at(l, pc, read)), text, 0)
              : FAST_NONE;
}

/* Keep the numbers of a record's fields in variables while the loop runs, where
 * nothing else in it could reach them and each turn needs them. */
static void fast_keep(FastLoop *l) {
  unsigned char *always = calloc(l->end - l->head, 1);
  if (!always) {
    zx_error("out of memory");
  }
  fast_always(l, always);
  for (uint32_t n = 0; n < l->field_count; n++) {
    const FastWeb *o = l->webs + l->fields[n];
    int needed = 0, written = 0, others = 0, writes = 0, able = 1;
    if (l->names_of[n] & FAST_METHOD || !o->entry || o->set) {
      continue;
    }
    for (uint32_t pc = l->head; pc < l->end && able; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      int read = op->op == ZX_OP_GET;
      if (!fast_inside(l, pc)) {
        continue;
      }
      if (fast_calls(op) && !fast_list_method(l, pc)) {
        others = 1;
        writes |= fast_call_writes(l, pc);
      }
      if ((!read && op->op != ZX_OP_SET) ||
          fast_text(l, pc, read ? 2 : 1) != l->names_of[n]) {
        continue;
      }
      const FastWeb *v = fast_at(l, pc, read ? 0 : 2);
      if (fast_outer(l, pc) != n) {
        others = 1;
        writes |= !read;
      } else if (read) {
        needed |= always[pc - l->head] && fast_number_class(v);
        able = v->cls != FAST_BOOL;
      } else {
        written = 1;
        able = fast_number_class(v);
      }
    }
    if (able && needed && !writes && !(written && others)) {
      l->kept[n] = written ? 2 : 1;
    }
  }
  free(always);
}

/* The array that the operation at PC reads or changes by an index, if it is the same
 * one for the whole loop. */
static const FastWeb *fast_steady(const FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  int read = op->op == ZX_OP_GET;
  if (l->leaf || (!read && op->op != ZX_OP_SET) || fast_text(l, pc, read ? 2 : 1)) {
    return NULL;
  }
  const FastWeb *w = fast_origin(l, fast_at(l, pc, read));
  return w->entry && !w->set && w->cls == FAST_VALUE && w->wants & WANTS_VIEW ? w
                                                                              : NULL;
}

/* Whether the loop only looks things up: it neither calculates more than its next index
 * nor holds another loop. */
static int fast_brief(const FastLoop *l) {
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    const ZxInstruction *op = l->f->code + pc;
    uint32_t next[2];
    double c;
    if (!fast_inside(l, pc)) {
      continue;
    }
    if (op->op == ZX_OP_TYPED || op->op == ZX_OP_I32 || op->op == ZX_OP_TYPED_CONVERT ||
        (op->op == ZX_OP_ARITH &&
         (op->args[1] >= 12 || (op->args[1] && op->args[1] < 6) ||
          (!op->args[1] && !fast_constant(l, pc, 2, &c) &&
           !fast_constant(l, pc, 3, &c))))) {
      return 0;
    }
    if (fast_block_end(l, pc) == pc + 1) {
      for (uint32_t n = fast_targets(l->f, pc + 1, next); n--;) {
        if (next[n] <= pc && next[n] != l->head) {
          return 0;
        }
      }
    }
  }
  return 1;
}

/* A loop asks for the kind of an array at every access. Choose the kinds that deserve
 * blocks where it is known. */
static void fast_copy_kinds(FastLoop *l) {
  int some = 0, numbers = 0, others = 0;
  for (uint32_t pc = l->head; pc < l->end; pc++) {
    if (fast_inside(l, pc) && fast_steady(l, pc)) {
      int read = l->f->code[pc].op == ZX_OP_GET;
      int number = fast_number_class(fast_at(l, pc, read ? 0 : 2));
      some = 1;
      numbers |= number;
      others |= !read && !number;
    }
  }
  if (some && numbers && !others) {
    l->copies[l->copy_count++] = FAST_DENSE;
    l->copies[l->copy_count++] = ZX_TA_F64;
    l->copies[l->copy_count++] = ZX_TA_U8;
  }
}

#include "fast_loop_code.h"
#include "fast_calls.h"
#include "fast_spares.h"
#include "typed_loops.h"
#endif
