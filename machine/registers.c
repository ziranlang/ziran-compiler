/* Decides where every value of a function lives: in a processor register or in the
 * frame.
 *
 * Positions count the steps twice: a step reads its operands at 2i and writes its
 * results at 2i + 1. A value is alive in ranges of positions, with holes where nobody
 * needs it. The values with the most uses for their length choose first. */
#include "registers.h"

/* First those that no parameter comes in. rax, rcx and rdx are up to spare.c, and xmm0
 * to xmm2 belong to the rules. */
static const unsigned char integer_order[] = {10, 11, 9, 8, 6, 7, 3, 5, 12, 13, 14, 15};
static const unsigned char float_order[] = {8,  9, 10, 11, 12, 13, 14,
                                            15, 7, 6,  5,  4,  3};

enum { RAX, RCX, RDX };

static int class_of(const Registers *r, uint32_t value) {
  return r->w->f->types[value] >= MT_F32 ? CLASS_FLOAT : CLASS_INTEGER;
}

/* ---------- where values are alive ---------- */

/* Whether split.c has anything to do with it. */
static int is_split(const Registers *r, uint32_t value) {
  const MachinePiece *piece = r->w->pieces + value;
  return piece->is_home || piece->home != V_NONE;
}

static void add_weight(uint32_t *sum, uint32_t weight) {
  *sum = *sum + weight < weight ? UINT32_MAX : *sum + weight;
}

static void add_range(Registers *r, Value *v, uint32_t start) {
  uint32_t end = v->open;
  v->open = 0;
  v->length += end - start;
  if (v->first != V_NONE && r->ranges[v->first].start == end) {
    r->ranges[v->first].start = start;
    return;
  }
  r->ranges = machine_longer(r->m, r->ranges, r->range_count, &r->range_capacity,
                             sizeof *r->ranges);
  r->ranges[r->range_count] = (Range){start, end, v->first};
  v->first = (uint32_t)r->range_count++;
}

static void read_value(void *data, uint32_t reg) {
  Registers *r = data;
  Value *v = r->values + reg;
  add_weight(&v->weight, r->weight);
  if (!v->open) {
    v->open = r->position + 1;
  }
}

static void write_value(void *data, uint32_t reg) {
  Registers *r = data;
  Value *v = r->values + reg;
  add_weight(&v->weight, r->weight);
  if (!v->open) {
    v->open = r->position + 2;
  }
  add_range(r, v, r->position + 1);
}

/* Which values are read before they are written, and which are written, for the ones
 * that live in more than one block. */
static void note_read(void *data, uint32_t reg) {
  Registers *r = data;
  uint32_t n = r->dense[reg];
  if (n && !has_bit(r->writes, n - 1)) {
    set_bit(r->reads, n - 1);
  }
}

static void note_write(void *data, uint32_t reg) {
  Registers *r = data;
  if (r->dense[reg]) {
    set_bit(r->writes, r->dense[reg] - 1);
  }
}

typedef struct {
  uint32_t *block; /* the one with everything about a value so far, plus one */
  uint32_t *dense;
  uint32_t now, count;
} Spread;

static void spread_read(void *data, uint32_t reg) {
  Spread *s = data;
  if (s->block[reg] != s->now && !s->dense[reg]) {
    s->dense[reg] = ++s->count;
  }
}

static void spread_write(void *data, uint32_t reg) {
  Spread *s = data;
  if (!s->block[reg]) {
    s->block[reg] = s->now;
  } else {
    spread_read(data, reg);
  }
}

/* Finds which values are alive before and after each block. */
static void find_alive(Registers *r) {
  const MachineWork *w = r->w;
  Spread spread = {.block = NEW(r->m, uint32_t, r->count + (size_t)1),
                   .dense = NEW(r->m, uint32_t, r->count + (size_t)1)};
  for (uint32_t k = 0; k < r->block_count; k++) {
    spread.now = k + 1;
    for (uint32_t i = r->blocks[k].first; i < r->blocks[k].end; i++) {
      machine_step_reads(w, w->steps + i, spread_read, &spread);
      machine_step_writes(w, w->steps + i, spread_write, &spread);
    }
  }
  r->dense = spread.dense;
  uint32_t words = (spread.count + 63) / 64, blocks = r->block_count;
  uint64_t *reads = NEW(r->m, uint64_t, (size_t)blocks *words + 1);
  uint64_t *writes = NEW(r->m, uint64_t, (size_t)blocks *words + 1);
  uint64_t *after = NEW(r->m, uint64_t, (size_t)blocks *words + 1);
  r->alive = reads;
  r->words_alive = words;
  r->after = after;
  uint32_t *value_of = NEW(r->m, uint32_t, spread.count + (size_t)1);
  r->value_of = value_of;
  for (uint32_t v = 0; v < r->count; v++) {
    if (r->dense[v]) {
      value_of[r->dense[v] - 1] = v;
    }
  }
  for (uint32_t k = 0; k < blocks; k++) {
    r->reads = reads + (size_t)k * words;
    r->writes = writes + (size_t)k * words;
    for (uint32_t i = r->blocks[k].first; i < r->blocks[k].end; i++) {
      machine_step_reads(w, w->steps + i, note_read, r);
      machine_step_writes(w, w->steps + i, note_write, r);
    }
  }
  /* READS becomes what is alive before each block. */
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = blocks; k-- > 0;) {
      const Block *b = r->blocks + k;
      uint64_t *out = after + (size_t)k * words, *in = reads + (size_t)k * words;
      for (uint32_t e = 0; e < b->next_count; e++) {
        const uint64_t *next = reads + (size_t)r->edges[b->next + e] * words;
        for (uint32_t n = 0; n < words; n++) {
          out[n] |= next[n];
        }
      }
      for (uint32_t n = 0; n < words; n++) {
        uint64_t alive = in[n] | (out[n] & ~writes[(size_t)k * words + n]);
        changed |= alive != in[n];
        in[n] = alive;
      }
    }
  }
}

/* Whether nobody reads what P writes before it is written again. After longjmp somebody
 * could. */
static int is_useless(const Registers *r, const MachineStep *p) {
  return !r->w->twice && !p->stays && IS_VALUE(p->to) && !r->values[p->to].open &&
         !(IS_VALUE(p->to2) && r->values[p->to2].open);
}

static void find_ranges(Registers *r) {
  const MachineWork *w = r->w;
  uint32_t words = r->words_alive;
  for (uint32_t k = r->block_count; k-- > 0;) {
    const Block *b = r->blocks + k;
    r->weight = b->weight;
    for (int side = 0; side < 2; side++) {
      const uint64_t *alive = (side ? r->alive : r->after) + (size_t)k * words;
      for (uint32_t n = 0; n < words; n++) {
        for (uint64_t bits = alive[n]; bits; bits &= bits - 1) {
          Value *v = r->values + r->value_of[64 * n + lowest_bit(bits)];
          if (!side) {
            v->open = 2 * b->end;
          } else if (v->open) {
            add_range(r, v, 2 * b->first);
          }
        }
      }
      if (side) {
        break;
      }
      for (uint32_t i = b->end; i-- > b->first;) {
        MachineStep *p = w->steps + i;
        r->position = 2 * i;
        if (is_useless(r, p)) {
          *p = (MachineStep){.kind = K_NOTHING,
                             .to = V_NONE,
                             .to2 = V_NONE,
                             .x = V_NONE,
                             .y = V_NONE,
                             .base = V_NONE,
                             .index = V_NONE};
          continue;
        }
        machine_step_writes(w, w->steps + i, write_value, r);
        machine_step_reads(w, w->steps + i, read_value, r);
      }
    }
  }
}

/* ---------- values that can share a place ---------- */

static int overlap(const Registers *r, const Value *a, const Value *b) {
  uint32_t x = a->first, y = b->first;
  while (x != V_NONE && y != V_NONE) {
    if (r->ranges[x].end <= r->ranges[y].start) {
      x = r->ranges[x].next;
    } else if (r->ranges[y].end <= r->ranges[x].start) {
      y = r->ranges[y].next;
    } else {
      return 1;
    }
  }
  return 0;
}

/* A place that is taken for TO is taken for FROM as well. Their ranges may overlap. */
static void add_ranges(Registers *r, Value *to, const Value *from) {
  uint32_t x = to->first, y = from->first, last = V_NONE;
  to->first = V_NONE;
  while (x != V_NONE || y != V_NONE) {
    int is_x = y == V_NONE || (x != V_NONE && r->ranges[x].start <= r->ranges[y].start);
    uint32_t least = is_x ? x : y;
    Range *range = r->ranges + least;
    if (is_x) {
      x = range->next;
    } else {
      y = range->next;
    }
    range->next = V_NONE;
    if (last != V_NONE && range->start <= r->ranges[last].end) {
      if (range->end > r->ranges[last].end) {
        r->ranges[last].end = range->end;
      }
      continue;
    }
    if (last == V_NONE) {
      to->first = least;
    } else {
      r->ranges[last].next = least;
    }
    last = least;
  }
}

typedef struct {
  const Registers *r;
  uint32_t a, b;
  int found;
} Writes;

static void find_write(void *data, uint32_t reg) {
  Writes *w = data;
  uint32_t v = value_for(w->r, reg);
  w->found |= v == w->a || v == w->b;
}

/* How long A and B are alive together, if that is only in one piece from the copy at
 * STEP on, within BLOCK, where nothing writes either of them: then both are the same.
 * This is so for the t of `t = s + x; s = t` in a loop if t is needed behind it. */
static uint32_t alive_as_copy(const Registers *r, uint32_t step, const Block *block,
                              uint32_t a, uint32_t b) {
  uint32_t x = r->values[a].first, y = r->values[b].first, end = 0;
  while (x != V_NONE && y != V_NONE) {
    const Range *p = r->ranges + x, *q = r->ranges + y;
    uint32_t from = p->start > q->start ? p->start : q->start;
    uint32_t to = p->end < q->end ? p->end : q->end;
    if (from < to) {
      if (end || from != 2 * step + 1 || to > 2 * block->end) {
        return 0;
      }
      end = to;
    }
    if (p->end <= q->end) {
      x = p->next;
    } else {
      y = q->next;
    }
  }
  Writes writes = {r, a, b, 0};
  for (uint32_t i = step + 1; 2 * i < end; i++) {
    machine_step_writes(r->w, r->w->steps + i, find_write, &writes);
  }
  return writes.found ? 0 : end - (2 * step + 1);
}

/* B is in the place of A from now on, which saves a move. */
static void note_join(Registers *r, uint32_t a, uint32_t b, uint32_t weight) {
  Value *to = r->values + a, *from = r->values + b;
  from->same = a;
  to->length += from->length;
  to->weight += from->weight;
  to->weight -= to->weight < 2 * weight ? to->weight : 2 * weight;
}

/* Puts B into A. They are never alive together. */
static void join(Registers *r, uint32_t a, uint32_t b, uint32_t weight) {
  Value *to = r->values + a, *from = r->values + b;
  uint32_t x = to->first, y = from->first, *link = &to->first;
  while (x != V_NONE || y != V_NONE) {
    uint32_t *least =
        y == V_NONE || (x != V_NONE && r->ranges[x].end <= r->ranges[y].start) ? &x
                                                                               : &y;
    *link = *least;
    link = &r->ranges[*least].next;
    *least = *link;
  }
  *link = V_NONE;
  note_join(r, a, b, weight);
}

typedef struct {
  uint32_t step, weight, block;
} Joint;

static int by_weight(const void *a, const void *b) {
  const Joint *x = a, *y = b;
  if (x->weight != y->weight) {
    return x->weight < y->weight ? 1 : -1;
  }
  return (x->step > y->step) - (x->step < y->step);
}

/* A value and its copy that are never alive together need only one place, or that are
 * only as long as they are the same. */
static void join_values(Registers *r) {
  const MachineWork *w = r->w;
  Joint *joints = RAW(r->m, Joint, w->step_count + 1);
  size_t count = 0;
  for (uint32_t k = 0; k < r->block_count; k++) {
    for (uint32_t i = r->blocks[k].first; i < r->blocks[k].end; i++) {
      const MachineStep *p = w->steps + i;
      if ((p->kind == K_MOVE || (p->kind == K_CONVERT && p->flags & STEP_CLEAN)) &&
          IS_VALUE(p->to) && IS_VALUE(p->x) && !is_split(r, p->to) &&
          !is_split(r, p->x) && class_of(r, p->to) == class_of(r, p->x) &&
          (w->f->types[p->to] == MT_V128) == (w->f->types[p->x] == MT_V128)) {
        joints[count++] = (Joint){i, r->blocks[k].weight, k};
      }
    }
  }
  qsort(joints, count, sizeof *joints, by_weight);
  for (size_t k = 0; k < count; k++) {
    const MachineStep *p = w->steps + joints[k].step;
    uint32_t a = value_for(r, p->to), b = value_for(r, p->x);
    if (a == b) {
      continue;
    }
    if (!overlap(r, r->values + a, r->values + b)) {
      join(r, a, b, joints[k].weight);
    } else if (p->kind == K_MOVE && !w->twice) {
      uint32_t together =
          alive_as_copy(r, joints[k].step, r->blocks + joints[k].block, a, b);
      if (together) {
        add_ranges(r, r->values + a, r->values + b);
        note_join(r, a, b, joints[k].weight);
        r->values[a].length -= together;
      }
    }
  }
}

/* ---------- wishes ---------- */

static void add_wish(Registers *r, uint32_t value, uint32_t with, uint32_t weight) {
  r->wishes = machine_longer(r->m, r->wishes, r->wish_count, &r->wish_capacity,
                             sizeof *r->wishes);
  r->wishes[r->wish_count++] = (Wish){with, weight, r->wishes_of[value]};
  r->wishes_of[value] = (uint32_t)r->wish_count;
}

static void want_same(Registers *r, uint32_t a, uint32_t b, uint32_t weight) {
  if (!IS_VALUE(a) || !IS_VALUE(b) || class_of(r, a) != class_of(r, b) ||
      r->w->pieces[a].is_home || r->w->pieces[b].is_home) {
    return;
  }
  a = value_for(r, a);
  b = value_for(r, b);
  if (a == b) {
    return;
  }
  add_wish(r, a, b, weight);
  add_wish(r, b, a, weight);
  Value *x = r->values + a, *y = r->values + b;
  if (weight > x->partner_weight) {
    x->partner = b;
    x->partner_weight = weight;
  }
  if (weight > y->partner_weight) {
    y->partner = a;
    y->partner_weight = weight;
  }
}

static void want(Registers *r, uint32_t value, uint32_t reg, uint32_t weight) {
  if (IS_VALUE(value) && reg < LARGEST) {
    Value *v = r->values + value_for(r, value);
    add_wish(r, value_for(r, value), V_FIXED + reg, weight);
    if (weight > v->wish_weight) {
      v->wish = (unsigned char)reg;
      v->wish_weight = weight;
    }
  }
}

static void find_wishes(Registers *r) {
  const MachineWork *w = r->w;
  r->wishes_of = NEW(r->m, uint32_t, r->count + (size_t)1);
  for (uint32_t k = 0; k < r->block_count; k++) {
    const Block *b = r->blocks + k;
    for (uint32_t i = b->first; i < b->end; i++) {
      const MachineStep *p = w->steps + i;
      switch (p->kind) {
      case K_ALU:
        if (p->detail == A_ADD) {
          /* lea adds to a third register. */
          want_same(r, p->to, p->x, b->weight / 2 + 1);
          break;
        }
        want_same(r, p->to, p->x, b->weight);
        if (p->detail != A_SUB) {
          want_same(r, p->to, p->y, b->weight / 2 + 1);
        }
        break;
      case K_MOVE:
      case K_SHIFT:
      case K_NEGATE:
      case K_INVERT:
      case K_FLOAT:
      case K_CONVERT:
      case K_VECTOR:
        want_same(r, p->to, p->x, b->weight);
        if (p->kind == K_SHIFT) {
          want(r, p->y, RCX, b->weight);
        } else if (IS_FIXED(p->x) && !class_of(r, p->to)) {
          want(r, p->to, p->x - V_FIXED, b->weight);
        }
        break;
      case K_DIVIDE:
        want(r, p->x, RAX, b->weight);
        want(r, p->to, p->detail & 1 ? RDX : RAX, b->weight);
        break;
      case K_CALL_SYMBOL:
      case K_CALL_VALUE:
      case K_RETURN:
      case S_PARAMETERS:
        for (uint32_t n = 0; n < w->groups[p->other].count; n++) {
          const MachineMove *move = w->moves + w->groups[p->other].first + n;
          want(r, move->value, move->fixed, b->weight);
        }
        break;
      default:
        break;
      }
    }
  }
}

/* ---------- giving out registers ---------- */

static void give_slot(Registers *r, uint32_t value) {
  Value *v = r->values + value;
  uint32_t bytes = r->w->f->types[value] == MT_V128 ? 16 : 8, k = 0;
  if (v->pinned) {
    k = r->slot_count;
  }
  while (k < r->slot_count &&
         (r->slots[k].bytes != bytes || !is_free(r, r->slots[k].used, v))) {
    k++;
  }
  if (k == r->slot_count) {
    if (k == r->slot_capacity) {
      uint32_t next = k ? 2 * k : 16;
      Slot *made = NEW(r->m, Slot, next);
      if (k) {
        memcpy(made, r->slots, k * sizeof *made);
      }
      r->slots = made;
      r->slot_capacity = next;
    }
    r->slots[r->slot_count++] =
        (Slot){.used = NEW(r->m, uint64_t, r->words), .bytes = bytes};
  }
  if (v->pinned) {
    memset(r->slots[k].used, 0xff, r->words * sizeof *r->slots[k].used);
  } else {
    take(r, r->slots[k].used, v);
  }
  r->w->places[value] = AT_FRAME + k; /* until the slots have their offsets */
}

/* PIECE lives in its home, which has its place taken for that time too. */
static void share_home(Registers *r, uint32_t piece) {
  uint32_t home = r->w->pieces[piece].home;
  add_ranges(r, r->values + home, r->values + piece);
  r->values[piece].same = home;
}

/* The first to choose are those that found a register before, the last are the homes.
 */
enum { TURN_OF_HOMES = 255 };

typedef struct {
  uint32_t value, turn;
  uint64_t rank;
} Turn;

static int by_rank(const void *a, const void *b) {
  const Turn *x = a, *y = b;
  if (x->turn != y->turn) {
    return x->turn < y->turn ? -1 : 1;
  }
  if (x->rank != y->rank) {
    return x->rank < y->rank ? 1 : -1;
  }
  return (x->value > y->value) - (x->value < y->value);
}

static int try_register(Registers *r, int class, uint32_t reg, const Value *v) {
  return is_free(r, r->used[class][reg], v);
}

/* The registers that keep VALUE for as long as it is alive. */
static uint32_t allowed_for(const Registers *r, uint32_t value) {
  int class = class_of(r, value);
  uint32_t allowed = class ? 0xfff8u : r->w->allocates ? 0xffc8u : 0xffe8u;
  if (!is_free(r, r->calls, r->values + value)) {
    allowed &= class ? 0 : KEPT_REGISTERS;
  }
  return allowed;
}

static void give_register(Registers *r, uint32_t value, uint32_t reg) {
  int class = class_of(r, value);
  take(r, r->used[class][reg], r->values + value);
  r->next_in[value] = r->first_in[class][reg];
  r->first_in[class][reg] = value + 1;
  r->w->places[value] = reg;
}

static int find_register(Registers *r, uint32_t value) {
  Value *v = r->values + value;
  int class = class_of(r, value);
  const unsigned char *order = class ? float_order : integer_order;
  uint32_t count = class ? sizeof float_order : sizeof integer_order,
           found = NO_REGISTER;
  uint32_t allowed = allowed_for(r, value);
  /* Saving one more register costs two accesses to memory, and so does a value there
   * that is used twice. */
  uint32_t new_ones = class ? 0 : KEPT_REGISTERS & ~r->w->saved;
  if (v->weight <= 2 * ONCE) {
    allowed &= ~new_ones;
  }
  uint32_t wishes[2] = {v->wish, NO_REGISTER};
  if (v->partner != V_NONE && r->w->places[v->partner] < LARGEST) {
    wishes[1] = r->w->places[v->partner];
  }
  if (v->partner_weight > v->wish_weight) {
    uint32_t first = wishes[0];
    wishes[0] = wishes[1];
    wishes[1] = first;
  }
  for (int k = 0; k < 2 && found == NO_REGISTER; k++) {
    if (wishes[k] < LARGEST && (allowed & ~new_ones) >> wishes[k] & 1 &&
        try_register(r, class, wishes[k], v)) {
      found = wishes[k];
    }
  }
  for (int pass = 0; pass < 2 && found == NO_REGISTER; pass++) {
    for (uint32_t k = 0; k < count && found == NO_REGISTER; k++) {
      uint32_t reg = order[k];
      if ((pass ? new_ones : ~new_ones) >> reg & 1 && allowed >> reg & 1 &&
          try_register(r, class, reg, v)) {
        found = reg;
      }
    }
  }
  if (found == NO_REGISTER) {
    return 0;
  }
  if (!class) {
    r->w->saved |= (1u << found) & KEPT_REGISTERS;
  }
  give_register(r, value, found);
  return 1;
}

/* Values that lost their register and choose again. LOOKS is how many values may still
 * be looked at, so that a very long function does not take long. */
typedef struct {
  uint32_t *values;
  uint32_t count;
  size_t looks;
} Losers;

/* Gives VALUE a register of others that are worth less, all of them together. What the
 * registers are worth only grows this way, so this comes to an end. */
static int push_out(Registers *r, uint32_t value, Losers *losers) {
  const Value *v = r->values + value;
  int class = class_of(r, value);
  uint32_t allowed =
      allowed_for(r, value) & (class ? ~0u : ~KEPT_REGISTERS | r->w->saved);
  uint64_t least = v->weight - v->weight / 8;
  uint32_t found = NO_REGISTER;
  for (uint32_t reg = 0; reg < LARGEST; reg++) {
    uint64_t sum = 0;
    if (!(allowed >> reg & 1)) {
      continue;
    }
    for (uint32_t n = r->first_in[class][reg]; n && sum < least;
         n = r->next_in[n - 1]) {
      if (!losers->looks) {
        return 0;
      }
      losers->looks--;
      const Value *other = r->values + n - 1;
      sum += overlap(r, other, v) ? other->weight : 0;
    }
    if (sum < least) {
      least = sum;
      found = reg;
    }
  }
  if (found == NO_REGISTER) {
    return 0;
  }
  uint32_t *link = &r->first_in[class][found];
  while (*link) {
    uint32_t other = *link - 1;
    if (overlap(r, r->values + other, v)) {
      *link = r->next_in[other];
      give_back(r, r->used[class][found], r->values + other);
      losers->values[losers->count++] = other;
    } else {
      link = r->next_in + other;
    }
  }
  give_register(r, value, found);
  return 1;
}

static void give_place(Registers *r, uint32_t value, Losers *losers) {
  int is_home = r->w->pieces[value].is_home;
  if (!is_home && !r->values[value].pinned &&
      (find_register(r, value) || push_out(r, value, losers))) {
    return;
  }
  if (r->w->pieces[value].home != V_NONE) {
    share_home(r, value);
  } else {
    give_slot(r, value);
  }
}

/* The register that a wish names, or something from LARGEST on. */
static uint32_t wished(const Registers *r, const Wish *wish) {
  return IS_VALUE(wish->with) ? r->w->places[value_for(r, wish->with)]
                              : wish->with - V_FIXED;
}

/* What the wishes of VALUE are worth that register REG fulfills. */
static uint64_t wishes_in(const Registers *r, uint32_t value, uint32_t reg) {
  uint64_t sum = 0;
  for (uint32_t n = r->wishes_of[value]; n; n = r->wishes[n - 1].next) {
    const Wish *wish = r->wishes + n - 1;
    sum += wished(r, wish) == reg ? wish->weight : 0;
  }
  return sum;
}

/* Moves VALUE to the register that fulfills most of its wishes. Those who chose after
 * it may be where it would like to be, or it may have a place there now. */
static void settle(Registers *r, uint32_t value) {
  enum { MOST = 8 }; /* wishes to look at */

  const Value *v = r->values + value;
  int class = class_of(r, value);
  uint32_t now = r->w->places[value], best = now, looks = 0;
  uint32_t allowed =
      allowed_for(r, value) & (class ? ~0u : ~KEPT_REGISTERS | r->w->saved);
  uint64_t most = wishes_in(r, value, now);
  for (uint32_t n = r->wishes_of[value]; n && looks < MOST;
       n = r->wishes[n - 1].next, looks++) {
    uint32_t reg = wished(r, r->wishes + n - 1);
    if (reg >= LARGEST || reg == best || !(allowed >> reg & 1)) {
      continue;
    }
    uint64_t sum = wishes_in(r, value, reg);
    if (sum > most && try_register(r, class, reg, v)) {
      most = sum;
      best = reg;
    }
  }
  if (best == now) {
    return;
  }
  uint32_t *link = &r->first_in[class][now];
  while (*link != value + 1) {
    link = r->next_in + *link - 1;
  }
  *link = r->next_in[value];
  give_back(r, r->used[class][now], v);
  give_register(r, value, best);
}

/* Lets values have rax, rcx and rdx, and then those in the frame what that set free. */
static void use_spare_registers(Registers *r, const Turn *turns, size_t count) {
  MachineWork *w = r->w;
  uint32_t *values = RAW(r->m, uint32_t, count + 1);
  for (size_t k = 0; k < count; k++) {
    values[k] = turns[k].value;
  }
  machine_spare(r, values, count);
  w->saved = w->allocates ? 1u << 5 : 0;
  for (size_t k = 0; k < count; k++) {
    uint32_t v = values[k];
    if (r->values[v].same == v && w->places[v] < LARGEST && !class_of(r, v)) {
      w->saved |= (1u << w->places[v]) & KEPT_REGISTERS;
    }
  }
  for (size_t k = 0; k < count; k++) {
    uint32_t v = values[k];
    if (r->values[v].same == v && w->places[v] >= AT_FRAME && !r->values[v].pinned &&
        !w->pieces[v].is_home) {
      find_register(r, v);
    }
  }
}

/* ---------- the frame ---------- */

typedef struct {
  uint32_t object;
  uint64_t size;
} Room;

static int by_size(const void *a, const void *b) {
  const Room *x = a, *y = b;
  if (x->size != y->size) {
    return x->size < y->size ? -1 : 1;
  }
  return (x->object > y->object) - (x->object < y->object);
}

static void lay_out_frame(Registers *r) {
  MachineWork *w = r->w;
  MachineFunction *f = w->f;
  uint64_t bytes = (w->out_bytes + 15u) & ~15u;
  unsigned char *has_value = NEW(r->m, unsigned char, r->slot_count + (size_t)1);
  for (uint32_t v = 0; v < r->count; v++) {
    if (w->places[v] != AT_NONE && w->places[v] >= AT_FRAME) {
      has_value[w->places[v] - AT_FRAME] = 1;
    }
  }
  for (uint32_t k = 0; k < r->slot_count; k++) {
    r->slots[k].offset = (uint32_t)bytes;
    bytes += has_value[k] ? r->slots[k].bytes : 0;
  }
  for (uint32_t v = 0; v < r->count; v++) {
    if (w->places[v] != AT_NONE && w->places[v] >= AT_FRAME) {
      w->places[v] = AT_FRAME + r->slots[w->places[v] - AT_FRAME].offset;
    }
  }
  unsigned char *needed = NEW(r->m, unsigned char, f->object_count + 1);
  for (size_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->base == V_STACK) {
      needed[p->symbol] = 1;
    }
    if (p->x == V_STACK) {
      needed[p->other] = 1;
    }
  }
  Room *rooms = NEW(r->m, Room, f->object_count + 1);
  size_t count = 0;
  w->object_place = NEW(r->m, uint32_t, f->object_count + 1);
  for (size_t k = 0; k < f->object_count; k++) {
    if (needed[k]) {
      rooms[count++] = (Room){(uint32_t)k, f->objects[k].size};
    }
  }
  qsort(rooms, count, sizeof *rooms, by_size);
  for (size_t k = 0; k < count; k++) {
    const MachineObject *object = f->objects + rooms[k].object;
    uint32_t alignment = object->alignment ? object->alignment : 1;
    if (alignment > 16) {
      zx_error("a variable on the stack cannot be aligned to %u bytes", alignment);
    }
    bytes = (bytes + alignment - 1) & ~(uint64_t)(alignment - 1);
    w->object_place[rooms[k].object] = (uint32_t)bytes;
    bytes += object->size;
    if (bytes > 1u << 27) {
      zx_error("the variables of a function are too large");
    }
  }
  /* The stack is a multiple of 16 plus 8 when a function starts. */
  uint32_t saved = 0;
  for (uint32_t reg = 0; reg < LARGEST; reg++) {
    saved += w->saved >> reg & 1;
  }
  if (bytes || !w->leaf || w->allocates) {
    bytes = ((bytes + 8 + 8 * saved + 15) & ~(uint64_t)15) - 8 - 8 * saved;
  }
  w->frame = (uint32_t)bytes;
}

/* Use a clean index directly in a scale or an address increment. Wait for
 * allocation: an i32 in the frame has only four bytes. The conversion must
 * die at the arithmetic instruction, with no intervening step. */
static void use_clean_indices(Registers *r) {
  MachineWork *w = r->w;
  for (uint32_t i = 1; i < w->step_count; i++) {
    MachineStep *op = w->steps + i, *extend = op - 1;
    if (op->kind != K_ALU || op->type != MT_I64 || extend->kind != K_CONVERT ||
        !(extend->flags & STEP_CLEAN) || !IS_VALUE(extend->x) ||
        !IS_VALUE(extend->to) || w->places[extend->x] >= LARGEST) {
      continue;
    }
    uint32_t *index;
    if (op->detail == A_MUL && op->y == V_NUMBER && op->x == extend->to) {
      index = &op->x;
    } else if (op->detail == A_ADD && op->y == extend->to && IS_VALUE(op->x) &&
               op->x != extend->to) {
      index = &op->y;
    } else {
      continue;
    }
    uint32_t first = r->values[value_for(r, extend->to)].first;
    if (first != V_NONE && r->ranges[first].start == 2 * i - 1 &&
        r->ranges[first].end == 2 * i + 1) {
      *index = extend->x;
      extend->kind = K_NOTHING;
    }
  }
}

/* Gives every value a place. Returns whether they have to choose again. */
static int give_places(MachineWork *w, int first, int last) {
  Registers r = {.w = w, .m = w->memory, .count = w->f->register_count};
  machine_find_blocks(&r);
  find_alive(&r);
  int quick = !w->level;
  if (first && !quick && !w->twice) {
    machine_use_copies(&r);
  }
  if (!quick && !w->twice && machine_webs(&r)) {
    r.count = w->f->register_count;
    find_alive(&r);
  }
  r.values = NEW(r.m, Value, r.count + (size_t)1);
  w->places = NEW(r.m, uint32_t, r.count + (size_t)1);
  w->saved = w->allocates ? 1u << 5 : 0; /* rbp */
  for (uint32_t v = 0; v < r.count; v++) {
    r.values[v].first = r.values[v].partner = V_NONE;
    r.values[v].wish = NO_REGISTER;
    r.values[v].same = v;
    w->places[v] = AT_NONE;
  }
  find_ranges(&r);
  join_values(&r);
  find_wishes(&r);
  r.words = (uint32_t)(2 * w->step_count + 63) / 64 + 1;
  r.calls = NEW(r.m, uint64_t, r.words);
  r.next_in = NEW(r.m, uint32_t, r.count + (size_t)1);
  for (int class = 0; class < CLASSES; class ++) {
    for (uint32_t reg = 0; reg < LARGEST; reg++) {
      r.used[class][reg] = NEW(r.m, uint64_t, r.words);
    }
  }
  for (uint32_t i = 0; i < w->step_count; i++) {
    const MachineStep *p = w->steps + i;
    if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE) {
      set_bit(r.calls, 2 * i + 1);
      if (p->flags & STEP_TWICE) {
        for (uint32_t v = 0; v < r.count; v++) {
          for (uint32_t n = r.values[v].same == v ? r.values[v].first : V_NONE;
               n != V_NONE; n = r.ranges[n].next) {
            r.values[v].pinned |=
                r.ranges[n].start <= 2 * i + 1 && 2 * i + 1 < r.ranges[n].end;
          }
        }
      }
    }
  }
  Turn *turns = RAW(r.m, Turn, r.count + (size_t)1);
  size_t count = 0;
  for (uint32_t v = 0; v < r.count; v++) {
    /* A home may be needed only by pieces that find no register. */
    if ((r.values[v].first != V_NONE || w->pieces[v].is_home) &&
        r.values[v].same == v) {
      const Value *value = r.values + v;
      const MachinePiece *piece = w->pieces + v;
      turns[count++] = (Turn){v, piece->is_home ? TURN_OF_HOMES : piece->round,
                              ((uint64_t)value->weight << 20) / (value->length + 4)};
    }
  }
  qsort(turns, count, sizeof *turns, by_rank);

  enum { LOOKS = 32 }; /* for each value; most functions need 2 at most */

  Losers losers = {.values = RAW(r.m, uint32_t, r.count + (size_t)1),
                   .looks = quick ? 0 : LOOKS * count};
  for (size_t k = 0; k < count; k++) {
    give_place(&r, turns[k].value, &losers);
    while (losers.count) {
      give_place(&r, losers.values[--losers.count], &losers);
    }
  }
  if (!quick) {
    /* From the last value of a calculation to the first */
    for (size_t k = 2 * count; k-- > 0;) {
      uint32_t v = turns[k % count].value;
      /* One that lives in its home has no register, whatever it had before. */
      if (r.values[v].same == v && w->places[v] < LARGEST) {
        settle(&r, v);
      }
    }
    use_spare_registers(&r, turns, count);
  }
  if (!quick && !last && machine_split(&r)) {
    return 1;
  }
  lay_out_frame(&r);
  for (uint32_t v = 0; v < r.count; v++) {
    w->places[v] = w->places[value_for(&r, v)];
  }
  if (!quick && !w->twice) {
    use_clean_indices(&r);
  }
  return 0;
}

uint32_t machine_piece(MachineWork *w, uint32_t like) {
  uint32_t v = machine_register(w->f, w->f->types[like]);
  if (v >= w->piece_count) {
    uint32_t next = 2 * v + 16;
    MachinePiece *made = NEW(w->memory, MachinePiece, next);
    memcpy(made, w->pieces, w->piece_count * sizeof *made);
    w->pieces = made;
    w->piece_count = next;
  }
  w->pieces[v] = w->pieces[like];
  return v;
}

static void count_read(void *data, uint32_t value) {
  ((uint32_t *)data)[value]++;
}

/* Equal extensions preserve equality and ordering (use unsigned order for
 * zero extension). In a bit test an unsigned byte masks the other high bits. */
static int can_compare_byte(const MachineStep *p, size_t before) {
  if ((p->kind != K_COMPARE && p->kind != K_BRANCH) || p->type != MT_I32 ||
      !IS_VALUE(p->x) || !IS_VALUE(p->y) || !before) {
    return 0;
  }
  const MachineStep *load = p - 1;
  if (load->kind != K_LOAD || load->detail > ML_S8 || load->stays || load->flags ||
      load->to != p->y) {
    return 0;
  }
  if (p->flags & FLAG_TEST) {
    return load->detail == ML_U8 && p->detail <= MC_NE;
  }
  return before >= 2 && p[-2].kind == K_LOAD && p[-2].to == p->x &&
         p[-2].detail == load->detail;
}

/* A post-increment saves the old index, updates it, then widens the saved
 * value for an address. Widen directly from the old index before the update.
 * Neither step of the update may use or overwrite the widened result. */
static int saved_index(const MachineStep *p, size_t before) {
  if (p->kind != K_CONVERT || p->type != MT_I32 || p->detail != MV_SIGN || before < 3 ||
      !IS_VALUE(p->x) || !IS_VALUE(p->to)) {
    return 0;
  }
  const MachineStep *save = p - 3, *add = p - 2, *update = p - 1;
  return save->kind == K_MOVE && save->type == MT_I32 && save->to == p->x &&
         IS_VALUE(save->x) && save->x != p->to && save->x != p->x &&
         add->kind == K_ALU && add->type == MT_I32 && add->y == V_NUMBER &&
         add->x == save->x && add->to != p->to && add->to != p->x &&
         update->kind == K_MOVE && update->type == MT_I32 && update->x == add->to &&
         update->to == save->x;
}

/* Fold before assigning registers so addresses stay live until the comparison
 * and widened indices get their own registers. Count uses only on demand. */
static void fold_single_uses(MachineWork *w) {
  uint32_t *reads = NULL;
  for (size_t i = 0; i < w->step_count; i++) {
    MachineStep *p = w->steps + i;
    int index = saved_index(p, i);
    if (index || can_compare_byte(p, i)) {
      if (!reads) {
        reads = NEW(w->memory, uint32_t, w->f->register_count + (size_t)1);
        for (size_t j = 0; j < w->step_count; j++) {
          machine_step_reads(w, w->steps + j, count_read, reads);
        }
      }
      if (index) {
        if (reads[p->x] == 1) {
          p->x = p[-3].x;
          p[-3] = *p;
          p->kind = K_NOTHING;
        }
      } else if (reads[p->y] == 1) {
        const MachineStep *load = p - 1;
        if (load->detail == ML_U8 && p->detail >= MC_LT && p->detail <= MC_GE) {
          p->detail += MC_ULT - MC_LT;
        }
        p->flags |= FLAG_BYTE;
        p->y = V_MEMORY;
        p->base = load->base;
        p->index = load->index;
        p->scale = load->scale;
        p->offset = load->offset;
        p->symbol = load->symbol;
        p->absolute = load->absolute;
        p[-1].kind = K_NOTHING;
      }
    }
  }
  if (reads) {
    size_t kept = 0;
    for (size_t i = 0; i < w->step_count; i++) {
      if (w->steps[i].kind != K_NOTHING) {
        w->steps[kept++] = w->steps[i];
      }
    }
    w->step_count = kept;
  }
}

void machine_registers(MachineWork *w) {
  enum { MOST_ROUNDS = 3 }; /* More find hardly anything. */

  if (w->level) {
    fold_single_uses(w);
  }
  w->piece_count = w->f->register_count;
  w->pieces = NEW(w->memory, MachinePiece, w->piece_count + (size_t)1);
  for (uint32_t v = 0; v < w->piece_count; v++) {
    w->pieces[v].home = V_NONE;
  }
  int round = 1;
  while (give_places(w, round == 1, round == MOST_ROUNDS)) {
    round++;
  }
}
