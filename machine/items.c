/* Turns the steps of a function into items: every operand gets its place, the values of
 * a call move to their registers, and jumps go straight to where they end up. */
#include "../gpu/shaders/machine_layout.glsl"
#include "plan.h"

typedef struct {
  const MachineWork *w;
  MachineItems *out;
  size_t first;         /* item of this function */
  unsigned char *used;  /* the labels that something goes to */
  unsigned char *pad;   /* and what they need in front of them: a PAD_, or 0 */
  uint32_t *label_step; /* where each label stands */
  uint32_t *label_item; /* and the item there */
  uint32_t *table_item; /* the first word of each table */
  uint32_t *early;     /* for a label at the end of a loop: the one of its copy, or 0 */
  uint32_t *end_first; /* for the start of a loop: the first step of its end, or 0 */
  uint32_t *end_last;  /* and the last one, which jumps back */
  uint32_t entry;      /* from the frame to the first argument on the stack */
  uint32_t frame;      /* the register with its address */
} Items;

enum { RSP = 4, RBP = 5 };

/* ---------- words ---------- */

static void *grown(void *list, size_t count, size_t *capacity, size_t size) {
  if (count < *capacity) {
    return list;
  }
  size_t next = *capacity ? 2 * *capacity : 1024;
  list = realloc(list, next * size);
  if (!list) {
    zx_error("out of memory");
  }
  *capacity = next;
  return list;
}

static uint32_t *item(Items *g, unsigned kind, unsigned type, unsigned result,
                      unsigned detail) {
  MachineItems *out = g->out;
  out->words =
      grown(out->words, out->count, &out->capacity, MI_WORDS * sizeof *out->words);
  uint32_t *made = out->words + MI_WORDS * out->count++;
  made[MI_KIND] = kind | type << MI_TYPE_SHIFT | result << MI_RESULT_SHIFT |
                  detail << MI_DETAIL_SHIFT |
                  (g->w->allocates ? FLAG_RBP << MI_FLAG_SHIFT : 0);
  made[MI_TO] = made[MI_X] = made[MI_Y] = made[MI_BASE] = made[MI_INDEX] = AT_NONE;
  made[MI_OFFSET] = made[MI_VALUE] = 0;
  return made;
}

static uint32_t relocation(Items *g, uint32_t symbol, uint32_t type, int64_t addend) {
  MachineItems *out = g->out;
  out->relocations = grown(out->relocations, out->relocation_count,
                           &out->relocation_capacity, sizeof *out->relocations);
  out->relocations[out->relocation_count] = (MachineRelocation){symbol, type, addend};
  return (uint32_t)out->relocation_count++;
}

static uint32_t place_of(const Items *g, uint32_t value) {
  if (IS_VALUE(value)) {
    return g->w->places[value];
  }
  return value == V_NUMBER   ? AT_NUMBER
         : value == V_MEMORY ? AT_MEMORY
         : IS_FIXED(value)   ? value - V_FIXED
                             : AT_NONE;
}

static void set_address(Items *g, uint32_t *made, const MachineStep *p) {
  uint32_t offset = (uint32_t)p->offset;
  if (p->base == V_NONE && !p->absolute) {
    return;
  }
  made[MI_KIND] |= (uint32_t)p->scale << MI_SCALE_SHIFT;
  made[MI_BASE] = p->base == V_OUT ? RSP : g->frame;
  if (p->base == V_SYMBOL) {
    int far = p->kind == K_LOAD && (p->flags & STEP_FAR);
    made[MI_BASE] = AT_SYMBOL;
    made[MI_INDEX] = relocation(g, p->symbol, far ? R_REX_GOTPCRELX : R_PC32,
                                (int64_t)p->offset - 4);
    return;
  }
  if (p->base == V_STACK) {
    offset += g->w->object_place[p->symbol];
  } else if (p->base == V_IN) {
    offset += g->entry;
  } else if (p->base != V_OUT) {
    made[MI_BASE] = place_of(g, p->base);
  }
  if (p->absolute) {
    made[MI_KIND] |= FLAG_ABSOLUTE << MI_FLAG_SHIFT;
    offset = relocation(g, p->symbol, R_32S, p->offset);
  }
  made[MI_INDEX] = place_of(g, p->index);
  made[MI_OFFSET] = offset;
  if (IS_VALUE(p->index) && g->w->f->types[p->index] == MT_I32) {
    made[MI_KIND] |= FLAG_NARROW << MI_FLAG_SHIFT;
  }
}

/* ---------- moves that happen at once ---------- */

typedef struct {
  uint32_t to, from;
  unsigned char type;
  uint32_t number;
} Copy;

static int is_floating(const Copy *c) {
  return c->type >= MT_F32;
}

static int is_register(uint32_t place) {
  return place < 16;
}

static void put_copy(Items *g, const Copy *c) {
  if (c->to == c->from) {
    return;
  }
  uint32_t *made = item(g, K_MOVE, c->type, c->type, 0);
  made[MI_TO] = c->to;
  made[MI_X] = c->from;
  made[MI_VALUE] = c->number;
}

/* Whether another copy still has to read the register that C writes. */
static int is_needed(const Copy *copies, uint32_t count, const Copy *c) {
  for (uint32_t k = 0; k < count; k++) {
    if (copies + k != c && copies[k].from == c->to &&
        is_floating(copies + k) == is_floating(c)) {
      return 1;
    }
  }
  return 0;
}

/* A register that a function need not preserve and that none of these copies between
 * registers uses: those from WAITING on are done. What lives on after a call or a
 * return is not in one. */
static uint32_t unused_register(const Copy *copies, uint32_t count, uint32_t waiting,
                                int floating) {
  static const unsigned char order[] = {0, 10, 11, 1, 2, 8, 9, 6, 7};
  uint32_t used = 0;
  for (uint32_t k = 0; k < count; k++) {
    if (is_floating(copies + k) == floating) {
      used |= is_register(copies[k].to) ? 1u << copies[k].to : 0;
      used |= k < waiting && is_register(copies[k].from) ? 1u << copies[k].from : 0;
    }
  }
  for (uint32_t k = 0; k < (floating ? 16 : sizeof order); k++) {
    uint32_t reg = floating ? k : order[k];
    if (!(used >> reg & 1)) {
      return reg;
    }
  }
  zx_error("no register is left for the arguments of a call");
}

static void put_copies(Items *g, Copy *copies, uint32_t count) {
  uint32_t left = count;
  /* What goes to memory needs no register and leaves some. */
  for (uint32_t k = 0; k < left;) {
    if (!is_register(copies[k].to) && is_register(copies[k].from)) {
      put_copy(g, copies + k);
      copies[k] = copies[--left];
    } else {
      k++;
    }
  }
  /* What comes from memory or is a number goes last. */
  uint32_t registers = 0;
  for (uint32_t k = 0; k < left; k++) {
    if (is_register(copies[k].from)) {
      Copy c = copies[k];
      copies[k] = copies[registers];
      copies[registers++] = c;
    }
  }
  uint32_t waiting = registers;
  while (waiting) {
    uint32_t k = 0;
    while (k < waiting && is_needed(copies, waiting, copies + k)) {
      k++;
    }
    if (k < waiting) {
      put_copy(g, copies + k);
      Copy c = copies[--waiting];
      copies[waiting] = copies[k];
      copies[k] = c;
      continue;
    }
    /* Registers that change places. There is one for that: eight at most have been
     * written or wait. The others are written last, from memory or with a number. */
    Copy saved = copies[0];
    saved.to = unused_register(copies, registers, waiting, is_floating(&saved));
    for (uint32_t n = 0; n < waiting; n++) {
      if (copies[n].from == saved.from && copies[n].type > saved.type &&
          is_floating(copies + n) == is_floating(&saved)) {
        saved.type = copies[n].type;
      }
    }
    put_copy(g, &saved);
    for (uint32_t n = 0; n < waiting; n++) {
      if (copies[n].from == saved.from &&
          is_floating(copies + n) == is_floating(&saved)) {
        copies[n].from = saved.to;
      }
    }
  }
  for (uint32_t k = registers; k < left; k++) {
    if (!is_register(copies[k].to)) {
      put_copy(g, copies + k);
    }
  }
  for (uint32_t k = registers; k < left; k++) {
    if (is_register(copies[k].to)) {
      put_copy(g, copies + k);
    }
  }
}

static void put_group(Items *g, uint32_t which, int incoming) {
  const MachineWork *w = g->w;
  MachineMoves group = w->groups[which];
  Copy *copies = NEW(w->memory, Copy, group.count + (size_t)1);
  uint32_t count = 0;
  for (uint32_t k = 0; k < group.count; k++) {
    const MachineMove *move = w->moves + group.first + k;
    uint32_t value = place_of(g, move->value);
    uint32_t fixed = move->fixed == V_IN ? AT_FRAME + g->entry + (uint32_t)move->offset
                                         : move->fixed;
    Copy c = {.to = incoming ? value : fixed,
              .from = incoming ? fixed : value,
              .type = move->type,
              .number = (uint32_t)move->number};
    if (c.to != AT_NONE) {
      copies[count++] = c;
    }
  }
  put_copies(g, copies, count);
}

/* ---------- jumps ---------- */

/* The step that a label leads to. */
static uint32_t step_at(const Items *g, uint32_t label) {
  uint32_t i = g->label_step[label];
  while (i < g->w->step_count &&
         (g->w->steps[i].kind == S_LABEL || g->w->steps[i].kind == K_NOTHING)) {
    i++;
  }
  return i;
}

/* Where a jump to LABEL ends up. */
static uint32_t end_of(const Items *g, uint32_t label) {
  for (int n = 0; n < 8; n++) {
    uint32_t i = step_at(g, label);
    if (i >= g->w->step_count || g->w->steps[i].kind != K_JUMP ||
        g->w->steps[i].target == label) {
      break;
    }
    label = g->w->steps[i].target;
  }
  return label;
}

/* Whether nothing is between the jump at step I and LABEL, apart from steps that are
 * not reached. */
static int is_next(const Items *g, uint32_t label, uint32_t i) {
  uint32_t at = g->label_step[label];
  int reached = 0;
  if (at <= i) {
    return 0;
  }
  for (i++; i < at; i++) {
    const MachineStep *p = g->w->steps + i;
    if (p->kind == S_LABEL) {
      reached |= g->used[p->target];
    } else if (reached && p->kind != K_NOTHING) {
      return 0;
    }
  }
  return 1;
}

/* LABEL, or the one of the same steps in front of a loop. */
static uint32_t way_to(const Items *g, uint32_t label) {
  return g->early[label] ? g->early[label] : label;
}

static void put_jump(Items *g, uint32_t label, uint32_t i) {
  if (!is_next(g, label, i)) {
    item(g, K_JUMP, 0, 0, 0)[MI_TO] = way_to(g, label);
  }
}

/* Before a jump that may run often */
static void put_pad(Items *g) {
  if (g->w->level > 1) {
    item(g, K_PAD, 0, 0, 0);
  }
}

static void put_test(Items *g, const MachineStep *p, uint32_t to, unsigned detail,
                     unsigned flags) {
  put_pad(g);
  uint32_t *made = item(g, K_BRANCH, p->type, 0, detail);
  made[MI_KIND] |= flags << MI_FLAG_SHIFT;
  made[MI_TO] = way_to(g, to);
  made[MI_X] = place_of(g, p->x);
  made[MI_Y] = place_of(g, p->y);
  made[MI_VALUE] = (uint32_t)p->value;
  set_address(g, made, p);
}

/* The branch P in the place of step I. */
static void put_branch(Items *g, const MachineStep *p, uint32_t i) {
  static const unsigned char opposite[MC_KINDS] = {
      MC_NE, MC_EQ, MC_GE, MC_GT, MC_LE, MC_LT, MC_UGE, MC_UGT, MC_ULE, MC_ULT};
  uint32_t yes = end_of(g, p->target), no = end_of(g, p->other);
  unsigned detail = p->detail, flags = p->flags;
  if (yes == no) {
    put_jump(g, yes, i);
    return;
  }
  if (is_next(g, yes, i)) {
    uint32_t label = yes;
    yes = no;
    no = label;
    if (p->type < MT_F32 || detail <= MC_NE) {
      detail = opposite[detail];
    } else {
      flags |= FLAG_NOT;
    }
  }
  put_test(g, p, yes, detail, flags);
  put_jump(g, no, i);
}

static void put_table(Items *g, const MachineStep *p) {
  put_pad(g);
  uint32_t *made = item(g, K_TABLE, p->type, 0, 0);
  made[MI_KIND] |= (p->flags & STEP_CLEAN ? FLAG_NARROW : 0) << MI_FLAG_SHIFT;
  made[MI_X] = place_of(g, p->x);
  made[MI_TO] = p->other; /* until the table has its place */
  if (g->w->fixed) {
    made[MI_KIND] |= FLAG_ABSOLUTE << MI_FLAG_SHIFT;
    made[MI_OFFSET] = relocation(g, V_NONE, R_32S, 0);
  }
}

/* The words of all tables, behind the code. */
static void put_words(Items *g) {
  /* All tables in this unit have the same entry size. Align the first
   * one once so a dispatch never reads across two cache lines. */
  if (g->w->tables_count) {
    put_pad(g);
  }
  for (uint32_t n = 0; n < g->w->tables_count; n++) {
    MachineMoves table = g->w->tables[n];
    uint32_t first = g->table_item[n] = (uint32_t)g->out->count;
    for (uint32_t k = 0; k < table.count; k++) {
      uint32_t *made = item(g, K_WORD, 0, 0, 0);
      made[MI_TO] = way_to(g, end_of(g, g->w->table_labels[table.first + k]));
      made[MI_X] = first;
      if (g->w->fixed) {
        made[MI_KIND] |= FLAG_ABSOLUTE << MI_FLAG_SHIFT;
        made[MI_OFFSET] = relocation(g, V_NONE, R_64, 0);
      }
    }
  }
}

/* ---------- steps ---------- */

static void put_step(Items *g, const MachineStep *p, uint32_t i);

static int goes_on(const MachineStep *p) {
  return !(p->kind == K_JUMP || p->kind == K_BRANCH || p->kind == K_TABLE ||
           p->kind == K_RETURN || p->kind == K_TRAP || p->kind == K_SWITCH_STACK ||
           ((p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE) &&
            (p->flags & STEP_NEVER)));
}

/* A jump back to a loop that begins with a test: the test instead of the jump. */
static int put_loop_test(Items *g, uint32_t label, uint32_t i) {
  enum { MOST = 5 };

  uint32_t at = step_at(g, label), end = at;
  if (at >= i) {
    return 0;
  }
  while (end < at + MOST && end < i && goes_on(g->w->steps + end) &&
         g->w->steps[end].kind < K_JUMP) {
    end++;
  }
  if (end >= at + MOST || end >= i || g->w->steps[end].kind != K_BRANCH) {
    return 0;
  }
  for (; at <= end; at++) {
    put_step(g, g->w->steps + at, i);
  }
  return 1;
}

static int is_empty(const Items *g, const MachineStep *p) {
  return p->kind == S_LABEL || p->kind == K_NOTHING ||
         (p->kind == K_MOVE && p->to != V_OUT &&
          place_of(g, p->to) == place_of(g, p->x));
}

/* A jump back to a switch that is a few steps further on: these steps and the switch
 * instead of the jump. The processor then predicts what follows each case by itself. */
static int put_loop_table(Items *g, uint32_t label, uint32_t i) {
  enum { MOST = 8 };

  const MachineWork *w = g->w;
  const MachineStep *way[MOST];
  uint32_t count = 0, jumps = 0, at = step_at(g, label);
  if (w->level < 2) {
    return 0;
  }
  for (;; at++) {
    if (at >= w->step_count || count == MOST) {
      return 0;
    }
    const MachineStep *p = w->steps + at;
    if (is_empty(g, p)) {
      continue;
    }
    if (p->kind == K_TABLE && at < i) {
      break;
    }
    if (p->kind == K_JUMP) {
      uint32_t next = step_at(g, end_of(g, p->target));
      if (next >= at || jumps++) {
        return 0;
      }
      at = next - 1;
      continue;
    }
    if (p->kind == K_BRANCH) {
      /* The test whether the table has the number */
      uint32_t table = step_at(g, p->other);
      if (table <= at || table >= w->step_count || w->steps[table].kind != K_TABLE) {
        return 0;
      }
      way[count++] = p;
      at = table - 1;
      continue;
    }
    if (!goes_on(p) || p->kind >= K_JUMP) {
      return 0;
    }
    way[count++] = p;
  }
  for (uint32_t k = 0; k < count; k++) {
    const MachineStep *p = way[k];
    if (p->kind == K_BRANCH) {
      put_test(g, p, end_of(g, p->target), p->detail, p->flags);
    } else {
      put_step(g, p, i);
    }
  }
  put_table(g, w->steps + at);
  return 1;
}

/* Step P in the place of step I. */
static void put_step(Items *g, const MachineStep *p, uint32_t i) {
  const MachineWork *w = g->w;
  uint32_t *made;
  switch (p->kind) {
  case S_LABEL:
    if (g->pad[p->target]) {
      item(g, K_PAD, 0, 0, g->pad[p->target]);
    }
    g->label_item[p->target] = (uint32_t)g->out->count;
    return;
  case S_PARAMETERS:
    put_group(g, p->other, 1);
    return;
  case K_NOTHING:
    return;
  case K_JUMP: {
    uint32_t label = end_of(g, p->target);
    if (!is_next(g, label, i) && !put_loop_test(g, label, i) &&
        !put_loop_table(g, label, i)) {
      put_jump(g, label, i);
    }
    return;
  }
  case K_BRANCH:
    put_branch(g, p, i);
    return;
  case K_TABLE:
    put_table(g, p);
    return;
  case K_RETURN:
    put_group(g, p->other, 0);
    made = item(g, K_RETURN, 0, 0, 0);
    made[MI_X] = w->saved;
    made[MI_VALUE] = w->frame;
    return;
  case K_CALL_VALUE:
    put_group(g, p->other, 0);
    item(g, K_CALL_VALUE, MT_I64, 0, 0)[MI_X] = place_of(g, p->x);
    return;
  case K_CALL_SYMBOL: {
    const MachineSymbol *symbol = w->unit->symbols + p->symbol;
    put_group(g, p->other, 0);
    if (symbol->place == MD_CODE && symbol->binding != MB_WEAK) {
      item(g, K_CALL, 0, 0, 0)[MI_TO] = symbol->function;
    } else {
      uint32_t to = relocation(g, p->symbol, R_PLT32, -4);
      item(g, K_CALL_SYMBOL, 0, 0, 0)[MI_INDEX] = to;
    }
    return;
  }
  case K_MOVE: {
    Copy c = {.type = p->type,
              .to =
                  p->to == V_OUT ? AT_FRAME + (uint32_t)p->offset : place_of(g, p->to),
              .from = place_of(g, p->x),
              .number = (uint32_t)p->value};
    put_copy(g, &c);
    return;
  }
  case K_NUMBER:
    if (w->level > 1 && (p->type == MT_F32 || p->type == MT_F64) && p->value &&
        is_register(place_of(g, p->to))) {
      /* One instruction from memory instead of two through rax. */
      MachineStep load = *p;
      load.kind = K_LOAD;
      load.detail = p->type == MT_F32 ? ML_F32 : ML_F64;
      load.flags = 0;
      load.value = 0;
      load.base = V_SYMBOL;
      load.symbol =
          machine_number_symbol(w->unit, p->type == MT_F32 ? 4 : 8, (uint64_t)p->value);
      put_step(g, &load, i);
      return;
    }
    made = item(g, K_NUMBER, p->type, p->type, 0);
    made[MI_TO] = place_of(g, p->to);
    made[MI_X] = (uint32_t)p->value;
    made[MI_Y] = p->type == MT_I64 || p->type == MT_F64
                     ? (uint32_t)((uint64_t)p->value >> 32)
                     : 0;
    return;
  case K_SELECT:
  case K_VECTOR:
    made = item(g, p->kind, p->type, p->result, p->detail);
    made[MI_KIND] |= (uint32_t)p->flags << MI_FLAG_SHIFT;
    made[MI_TO] = place_of(g, p->to);
    made[MI_X] = place_of(g, p->x);
    made[MI_Y] = place_of(g, p->y);
    made[MI_BASE] = place_of(g, p->base);
    made[MI_INDEX] = place_of(g, p->index);
    made[MI_VALUE] = (uint32_t)p->value;
    return;
  case K_OVERFLOW:
    made = item(g, p->kind, p->type, p->result, p->detail);
    made[MI_TO] = place_of(g, p->to);
    made[MI_BASE] = place_of(g, p->to2);
    made[MI_X] = place_of(g, p->x);
    made[MI_Y] = place_of(g, p->y);
    made[MI_VALUE] = (uint32_t)p->value;
    return;
  case K_COPY:
    made = item(g, p->kind, p->type, p->result, 0);
    set_address(g, made, p);
    made[MI_VALUE] = (uint32_t)p->value;
    made[MI_X] = p->x == V_STACK ? g->frame : place_of(g, p->x);
    made[MI_Y] = (uint32_t)p->from;
    if (p->x == V_STACK) {
      made[MI_Y] += w->object_place[p->other];
    }
    return;
  case K_THREAD:
    made = item(g, p->kind, p->type, p->result, 0);
    made[MI_TO] = place_of(g, p->to);
    made[MI_INDEX] = relocation(g, p->symbol, R_TPOFF32, 0);
    return;
  case K_ALLOCATE:
    made = item(g, p->kind, p->type, p->result, 0);
    made[MI_TO] = place_of(g, p->to);
    made[MI_X] = place_of(g, p->x);
    made[MI_Y] = place_of(g, p->y);
    made[MI_VALUE] = (w->out_bytes + 15) & ~15u;
    return;
  default:
    if (p->kind == K_CONVERT && p->flags & STEP_CLEAN &&
        place_of(g, p->to) == place_of(g, p->x) && is_register(place_of(g, p->x))) {
      return;
    }
    made = item(g, p->kind, p->type, p->result, p->detail);
    made[MI_KIND] |=
        (uint32_t)(p->kind == K_LOAD || p->kind == K_CONVERT ? 0 : p->flags)
        << MI_FLAG_SHIFT;
    made[MI_TO] = place_of(g, p->to);
    made[MI_X] = place_of(g, p->x);
    made[MI_Y] = place_of(g, p->y);
    made[MI_VALUE] = (uint32_t)p->value;
    set_address(g, made, p);
    return;
  }
}

/* ---------- the ends of loops ---------- */

/* `if (x) continue;` jumps to the last steps of a loop, which jump back to its start.
 * This finds such steps for a second copy in front of the start: one jump instead of
 * two. A loop that is entered by its test needs no other jump for that. */
static void find_ends(Items *g) {
  enum { MOST = 3 };

  const MachineStep *steps = g->w->steps;
  uint32_t labels = g->w->label_count;
  /* The last step that jumps forward to each label */
  uint32_t *from = NEW(g->w->memory, uint32_t, labels + (size_t)1);
  for (uint32_t i = 0; i < g->w->step_count; i++) {
    if (steps[i].kind == K_JUMP || steps[i].kind == K_BRANCH) {
      uint32_t to[2] = {end_of(g, steps[i].target), 0};
      to[1] = steps[i].kind == K_BRANCH ? end_of(g, steps[i].other) : to[0];
      for (int n = 0; n < 2; n++) {
        if (g->label_step[to[n]] > i && !is_next(g, to[n], i)) {
          from[to[n]] = i;
        }
      }
    }
  }
  for (uint32_t i = 0; i < g->w->step_count; i++) {
    if (steps[i].kind != K_BRANCH) {
      continue;
    }
    uint32_t yes = g->label_step[end_of(g, steps[i].target)];
    uint32_t no = g->label_step[end_of(g, steps[i].other)];
    uint32_t start = yes < no ? yes : no, first = 0, count = 0;
    if (start >= i || (yes < i && no < i)) {
      continue;
    }
    for (uint32_t k = i; k-- > start + 1;) {
      const MachineStep *p = steps + k;
      if (p->kind == S_LABEL) {
        first = from[p->target] > start ? k : first;
      } else if (p->kind != K_NOTHING &&
                 (!goes_on(p) || p->kind >= K_JUMP || count++ == MOST)) {
        break;
      }
    }
    while (start &&
           (steps[start - 1].kind == S_LABEL || steps[start - 1].kind == K_NOTHING)) {
      start--;
    }
    if (!first || !start || g->end_first[start]) {
      continue;
    }
    g->end_first[start] = first;
    g->end_last[start] = i;
    for (uint32_t k = first; k < i; k++) {
      if (steps[k].kind == S_LABEL) {
        g->early[steps[k].target] = ++labels;
      }
    }
  }
}

/* The end of the loop that starts at step I, in front of it. REACHED: something runs
 * into the loop from above. */
static void put_end(Items *g, uint32_t i, int reached) {
  const MachineStep *steps = g->w->steps;
  uint32_t last = g->end_last[i];
  if (reached) {
    uint32_t start = end_of(g, steps[last].target);
    start = g->label_step[start] < last ? start : end_of(g, steps[last].other);
    item(g, K_JUMP, 0, 0, 0)[MI_TO] = start;
  }
  for (uint32_t k = g->end_first[i]; k < last; k++) {
    if (steps[k].kind == S_LABEL) {
      g->label_item[g->early[steps[k].target]] = (uint32_t)g->out->count;
    } else {
      put_step(g, steps + k, i);
    }
  }
  put_branch(g, steps + last, i - 1);
}

/* Marks the labels of small loops without another one in them, which jump back to there
 * from below. What makes room for these jumps goes in front of the loop. Marks the
 * cases of switches in loops too, and returns whether there are any. */
static int find_pads(Items *g) {
  const MachineWork *w = g->w;
  uint32_t *last = NEW(w->memory, uint32_t, w->label_count + (size_t)1);
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->kind == K_JUMP || p->kind == K_BRANCH) {
      uint32_t to = end_of(g, p->target);
      last[to] = g->label_step[to] < i ? i : last[to];
      to = p->kind == K_BRANCH ? end_of(g, p->other) : to;
      last[to] = g->label_step[to] < i ? i : last[to];
    }
  }
  uint32_t around = V_NONE; /* the loop that began last */
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->kind == S_LABEL && last[p->target]) {
      if (around != V_NONE && last[around] > i) {
        g->pad[around] = 0;
      }
      around = p->target;
      g->pad[around] = PAD_LOOP;
    }
  }
  for (uint32_t i = 0; i < w->step_count; i++) {
    /* These have their end in front, so the start is in the middle. */
    for (uint32_t k = i; g->end_first[i] && w->steps[k].kind == S_LABEL; k++) {
      g->pad[w->steps[k].target] = 0;
    }
  }
  int found = 0;
  uint32_t until = 0; /* the end of the loops so far */
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->kind == S_LABEL && last[p->target] > until) {
      until = last[p->target];
    } else if (p->kind == K_TABLE && i < until) {
      MachineMoves table = w->tables[p->other];
      for (uint32_t k = 0; k < table.count; k++) {
        g->pad[end_of(g, w->table_labels[table.first + k])] = PAD_CASE;
      }
      found = 1;
    }
  }
  return found;
}

/* Whether the jump or branch at step I leaves out a jump to what comes next. */
static int runs_on(const Items *g, uint32_t i) {
  const MachineStep *p = g->w->steps + i;
  return ((p->kind == K_JUMP || p->kind == K_BRANCH) &&
          is_next(g, end_of(g, p->target), i)) ||
         (p->kind == K_BRANCH && is_next(g, end_of(g, p->other), i));
}

uint32_t machine_items(const MachineWork *w, MachineItems *out) {
  Items g = {.w = w, .out = out, .first = out->count};
  g.label_step = NEW(w->memory, uint32_t, w->label_count + (size_t)1);
  g.label_item = NEW(w->memory, uint32_t, 2 * w->label_count + (size_t)1);
  g.pad = NEW(w->memory, unsigned char, w->label_count + (size_t)1);
  g.early = NEW(w->memory, uint32_t, w->label_count + (size_t)1);
  g.end_first = NEW(w->memory, uint32_t, w->step_count + (size_t)1);
  g.end_last = NEW(w->memory, uint32_t, w->step_count + (size_t)1);
  g.table_item = NEW(w->memory, uint32_t, w->tables_count + (size_t)1);
  g.entry = w->frame + 8;
  g.frame = w->allocates ? RBP : RSP;
  for (uint32_t reg = 0; reg < 16; reg++) {
    g.entry += 8 * (w->saved >> reg & 1);
  }
  g.used = NEW(w->memory, unsigned char, w->label_count + (size_t)1);
  for (uint32_t i = 0; i < w->step_count; i++) {
    if (w->steps[i].kind == S_LABEL) {
      g.label_step[w->steps[i].target] = i;
    }
  }
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->kind == K_JUMP || p->kind == K_BRANCH) {
      g.used[end_of(&g, p->target)] = 1;
      if (p->kind == K_BRANCH) {
        g.used[end_of(&g, p->other)] = 1;
      }
    }
  }
  for (size_t k = 0; k < w->table_count; k++) {
    g.used[end_of(&g, w->table_labels[k])] = 1;
  }
  if (w->level > 1) {
    find_ends(&g);
    if (find_pads(&g)) {
      item(&g, K_PAD, 0, 0, PAD_START);
      g.first = out->count;
    }
  }
  uint32_t *made = item(&g, K_HEAD, 0, 0, 0);
  made[MI_X] = w->saved;
  made[MI_VALUE] = w->frame;
  int reached = 1, above = 0;
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (g.end_first[i]) {
      put_end(&g, i, reached || above);
      reached = 1;
    }
    if (p->kind == S_LABEL) {
      reached |= g.used[p->target];
    }
    if (reached || p->kind == S_LABEL) {
      put_step(&g, p, i);
      above = reached && !goes_on(p) ? runs_on(&g, i) : above;
      reached = reached && goes_on(p);
    }
  }
  put_words(&g);
  for (size_t k = g.first; k < out->count; k++) {
    uint32_t *words = out->words + MI_WORDS * k, kind = words[MI_KIND] & 255;
    if (kind == K_JUMP || kind == K_BRANCH || kind == K_WORD) {
      uint32_t to = words[MI_TO] = g.label_item[words[MI_TO]];
      if (kind != K_WORD && to <= k && to > g.first &&
          (out->words[MI_WORDS * (to - 1)] & 255) == K_PAD) {
        out->words[MI_WORDS * (to - 1) + MI_TO] = (uint32_t)k;
      }
    } else if (kind == K_TABLE) {
      words[MI_TO] = g.table_item[words[MI_TO]];
    }
    if ((kind == K_WORD || kind == K_TABLE) && w->fixed) {
      out->relocations[words[MI_OFFSET]].addend = words[MI_TO];
    }
  }
  return (uint32_t)g.first;
}

void machine_finish_items(MachineItems *out) {
  for (size_t k = 0; k < out->count; k++) {
    uint32_t *words = out->words + MI_WORDS * k;
    if ((words[MI_KIND] & 255) == K_CALL) {
      words[MI_TO] = out->function_item[words[MI_TO]];
    }
  }
}
