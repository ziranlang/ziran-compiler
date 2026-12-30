/* Hands out rax, rcx and rdx. The rules work in them, so a value can have one of them
 * only where no step needs it for that, which is known once the other values have their
 * places. That goes to values that found no register, to those that a call or a return
 * wants there, and to those in a register that the function has to save for them. */
#include "registers.h"

enum { RAX, RCX, RDX, SPARE };

/* What the rules for a step do to these registers, a bit for each. */
typedef struct {
  unsigned char lost;    /* overwritten: nothing else can stay there */
  unsigned char early;   /* and that before all operands are read, */
  unsigned char early_x; /* before x is read */
  unsigned char late;    /* no place for the result */
} Needs;

typedef struct {
  Registers *r;
  MachineWork *w;
  Needs *needs;              /* of each step */
  uint64_t *needed[SPARE];   /* the steps that need each register for anything */
  uint32_t *first_use;       /* of each value, in USES */
  uint32_t *uses, *fill;     /* steps */
  uint64_t *reserved[SPARE]; /* positions between a call and who takes its result */
} Spare;

/* ---------- what the rules need ---------- */

static uint32_t place_of(const Spare *s, uint32_t value) {
  return s->w->places[value_for(s->r, value)];
}

static int is_in_frame(const Spare *s, uint32_t value) {
  return IS_VALUE(value) && place_of(s, value) >= AT_FRAME;
}

static int is_in(const Spare *s, uint32_t value, uint32_t reg) {
  return IS_VALUE(value) && place_of(s, value) == reg;
}

static int is_same_place(const Spare *s, uint32_t a, uint32_t b) {
  return IS_VALUE(a) && IS_VALUE(b) && place_of(s, a) == place_of(s, b);
}

/* The registers for the parts of an address that are in the frame. */
static unsigned for_address(const Spare *s, const MachineStep *p) {
  return (unsigned)(is_in_frame(s, p->base) << RCX | is_in_frame(s, p->index) << RDX);
}

static int is_in_register(const Spare *s, uint32_t value) {
  return IS_FIXED(value) || (IS_VALUE(value) && !is_in_frame(s, value));
}

/* A comparison of two places in memory needs one of them in a register. */
static unsigned for_compare(const Spare *s, const MachineStep *p) {
  return p->type < MT_F32 && p->y != V_NUMBER && !is_in_register(s, p->x) &&
         !is_in_register(s, p->y); /* RAX */
}

static int has_two_flags(const MachineStep *p) {
  return p->type >= MT_F32 && p->detail <= MC_NE;
}

static Needs needs_of(const Spare *s, const MachineStep *p) {
  unsigned result = is_in_frame(s, p->to) ? 1u << RAX : 0;
  unsigned number = p->y == V_NUMBER ? 1u << RCX : 0;
  Needs n = {0};
  switch (p->kind) {
  case K_MOVE:
    if (p->type < MT_F32 && is_in_frame(s, p->x) &&
        (p->to == V_OUT || is_in_frame(s, p->to))) {
      n.lost = 1u << RAX;
    }
    break;
  case K_NUMBER:
    n.lost = (unsigned char)(p->type >= MT_F32 && p->value ? 1u << RAX : result);
    break;
  case K_THREAD:
    n.lost = (unsigned char)result;
    break;
  case K_ADDRESS:
  case K_LOAD:
    n.early = n.early_x = (unsigned char)for_address(s, p);
    n.lost = (unsigned char)(n.early | (p->result < MT_F32 ? result : 0));
    break;
  case K_STORE:
  case K_ALU_STORE:
    n.lost =
        (unsigned char)(for_address(s, p) |
                        (p->type < MT_F32 && is_in_frame(s, p->x) ? 1u << RAX : 0));
    n.early = n.early_x = n.lost;
    break;
  case K_ALU:
    n.late = (unsigned char)for_address(s, p);
    n.lost = (unsigned char)(n.late | result);
    if (p->y == V_MEMORY &&
        (is_same_place(s, p->to, p->base) || is_same_place(s, p->to, p->index))) {
      n.lost |= 1u << RAX;
    }
    n.early = n.early_x = n.lost;
    break;
  case K_SHIFT:
    n.lost = (unsigned char)result;
    if (p->y != V_NUMBER) {
      n.late = 1u << RCX;
      if (!is_in(s, p->y, RCX)) {
        n.lost |= 1u << RCX;
        n.early = n.early_x = 1u << RCX;
      }
    }
    break;
  case K_DIVIDE:
    n.lost = n.early = (unsigned char)(1u << RAX | 1u << RDX | number);
    n.early_x = (unsigned char)number;
    break;
  case K_NEGATE:
  case K_INVERT:
    n.lost = (unsigned char)result;
    break;
  case K_COMPARE:
    n.early = n.early_x = (unsigned char)(for_address(s, p) | for_compare(s, p));
    n.lost = (unsigned char)(n.early | 1u << RAX | (has_two_flags(p) ? 1u << RCX : 0));
    break;
  case K_BRANCH:
    n.lost = (unsigned char)(for_address(s, p) | for_compare(s, p));
    n.early = n.early_x = n.lost;
    break;
  case K_SELECT:
    n.early_x = (unsigned char)for_compare(s, p);
    n.early = n.early_x;
    if (p->result < MT_F32) {
      n.early |= (unsigned char)(1u << RDX | (has_two_flags(p) ? 1u << RCX : 0));
    }
    n.lost = n.early;
    break;
  case K_FLOAT:
    n.lost = n.early = n.early_x = (unsigned char)for_address(s, p);
    break;
  case K_CONVERT:
    if (p->detail == MV_UNSIGNED || p->detail == MV_TO_UNSIGNED) {
      n.lost = 1u << RAX | 1u << RCX;
    } else {
      n.lost = (unsigned char)(p->result < MT_F32 ? result : 0);
    }
    break;
  case K_BITS:
    n.lost = 1u << RAX | 1u << RCX | 1u << RDX;
    if (p->detail == B_CLZ || p->detail == B_CTZ || p->detail == B_BSWAP ||
        p->detail == B_BSWAP16) {
      n.lost = (unsigned char)(is_in_frame(s, p->x) ? 1u << RAX : result);
    } else if (p->detail == B_HIGH || p->detail == B_UHIGH) {
      n.early = (unsigned char)(1u << RAX | number);
      n.early_x = (unsigned char)number;
    }
    break;
  case K_OVERFLOW:
    n.lost = 1u << RAX | 1u << RCX | 1u << RDX;
    n.early = (unsigned char)(1u << RAX | number);
    n.early_x = (unsigned char)number;
    n.late = 1u << RCX;
    break;
  case K_TABLE:
    n.lost = 1u << RAX | 1u << RCX;
    break;
  case K_COPY:
    n.lost = (unsigned char)(is_in_frame(s, p->base) << RCX |
                             is_in_frame(s, p->x) << RDX | (p->value % 16 != 0) << RAX);
    n.early = n.early_x = n.lost;
    break;
  case K_CLEAR:
    n.lost = n.early = n.early_x = (unsigned char)(is_in_frame(s, p->base) << RCX);
    break;
  case K_VECTOR:
    n.lost = (unsigned char)(p->result < MT_F32 ? result : 0);
    break;
  case K_CALL_SYMBOL:
  case K_CALL_VALUE:
    n.lost = 1u << RAX | 1u << RCX | 1u << RDX;
    break;
  case S_PARAMETERS:
    for (uint32_t k = 0; k < s->w->groups[p->other].count; k++) {
      const MachineMove *move = s->w->moves + s->w->groups[p->other].first + k;
      if (move->fixed == V_IN && is_in_frame(s, move->value)) {
        n.late = 1u << RAX; /* on its way from one place in memory to another */
      }
    }
    break;
  case S_LABEL:
  case K_NOTHING:
  case K_JUMP:
  case K_RETURN:
  case K_TRAP:
  case K_FENCE:
  case K_PAUSE:
    break;
  default:
    n.lost = n.early = n.early_x = n.late = 1u << RAX | 1u << RCX | 1u << RDX;
    break;
  }
  return n;
}

static void set_needs(Spare *s, uint32_t step, Needs n) {
  s->needs[step] = n;
  unsigned any = n.lost | n.early | n.early_x | n.late;
  for (unsigned reg = 0; reg < SPARE; reg++) {
    if (any >> reg & 1) {
      set_bit(s->needed[reg], step);
    } else {
      s->needed[reg][step / 64] &= ~(UINT64_C(1) << step % 64);
    }
  }
}

/* ---------- uses ---------- */

static void count_use(void *data, uint32_t value) {
  Spare *s = data;
  s->first_use[value_for(s->r, value) + 1]++;
}

typedef struct {
  Spare *s;
  uint32_t step;
} At;

static void note_use(void *data, uint32_t value) {
  const At *at = data;
  Spare *s = at->s;
  uint32_t v = value_for(s->r, value);
  s->uses[s->first_use[v] + s->fill[v]++] = at->step;
}

static void find_uses(Spare *s) {
  const MachineWork *w = s->w;
  s->first_use = NEW(s->r->m, uint32_t, s->r->count + (size_t)2);
  s->fill = NEW(s->r->m, uint32_t, s->r->count + (size_t)1);
  for (uint32_t i = 0; i < w->step_count; i++) {
    machine_step_reads(w, w->steps + i, count_use, s);
    machine_step_writes(w, w->steps + i, count_use, s);
  }
  for (uint32_t v = 0; v < s->r->count; v++) {
    s->first_use[v + 1] += s->first_use[v];
  }
  s->uses = RAW(s->r->m, uint32_t, s->first_use[s->r->count] + (size_t)1);
  for (uint32_t i = 0; i < w->step_count; i++) {
    At at = {.s = s, .step = i};
    machine_step_reads(w, w->steps + i, note_use, &at);
    machine_step_writes(w, w->steps + i, note_use, &at);
  }
}

typedef struct {
  const Registers *r;
  uint32_t value;
  int found;
} Search;

static void look(void *data, uint32_t value) {
  Search *search = data;
  search->found |= value_for(search->r, value) == search->value;
}

/* ---------- trying ---------- */

/* Whether step I lets V be in REG, where V is alive before it, after it or both. */
static int is_allowed(const Spare *s, uint32_t i, uint32_t v, unsigned reg, int before,
                      int after) {
  const MachineStep *p = s->w->steps + i;
  Needs n = s->needs[i];
  Search result = {.r = s->r, .value = v};
  machine_step_writes(s->w, p, look, &result);
  if (result.found ? n.late >> reg & 1 : after && n.lost >> reg & 1) {
    return 0;
  }
  if (!before) {
    return 1;
  }
  int only_x = IS_VALUE(p->x) && value_for(s->r, p->x) == v;
  uint32_t others[3] = {p->y, p->base, p->index};
  for (int k = 0; k < 3; k++) {
    only_x &= !IS_VALUE(others[k]) || value_for(s->r, others[k]) != v;
  }
  if (!(n.early >> reg & 1) || (only_x && !(n.early_x >> reg & 1))) {
    return 1;
  }
  /* It is no operand if it only stays alive, which was no problem. */
  Search operand = {.r = s->r, .value = v};
  machine_step_reads(s->w, p, look, &operand);
  return !operand.found;
}

/* Whether the steps let V be in REG where it is alive. */
static int fits(const Spare *s, uint32_t v, unsigned reg) {
  const Registers *r = s->r;
  for (uint32_t n = r->values[v].first; n != V_NONE; n = r->ranges[n].next) {
    uint32_t start = r->ranges[n].start, end = r->ranges[n].end;
    uint32_t first = start / 2, last = (end - 1) / 2;
    for (uint32_t word = first / 64; word <= last / 64; word++) {
      for (uint64_t bits = s->needed[reg][word] & bits_of(word, first, last + 1); bits;
           bits &= bits - 1) {
        uint32_t i = 64 * word + lowest_bit(bits);
        if (!is_allowed(s, i, v, reg, start <= 2 * i, 2 * i + 1 < end)) {
          return 0;
        }
      }
    }
  }
  return 1;
}

/* Moves V to REG if everything there and in the steps that use V allows it. */
static int try_spare(Spare *s, uint32_t v, unsigned reg) {
  MachineWork *w = s->w;
  const Registers *r = s->r;
  if (!is_free(r, r->used[CLASS_INTEGER][reg], r->values + v) ||
      !is_free(r, s->reserved[reg], r->values + v)) {
    return 0;
  }
  uint32_t old = w->places[v], first = s->first_use[v], end = s->first_use[v + 1];
  Needs *before = RAW(s->r->m, Needs, end - first + (size_t)1);
  w->places[v] = reg;
  int works = 1;
  for (uint32_t n = first; n < end; n++) {
    before[n - first] = s->needs[s->uses[n]];
  }
  for (uint32_t n = first; n < end; n++) {
    Needs then = s->needs[s->uses[n]], now = needs_of(s, w->steps + s->uses[n]);
    works &= !((now.lost & ~then.lost) | (now.early & ~then.early) |
               (now.early_x & ~then.early_x) | (now.late & ~then.late));
    set_needs(s, s->uses[n], now);
  }
  if (works && fits(s, v, reg)) {
    if (old < LARGEST) {
      give_back(s->r, s->r->used[CLASS_INTEGER][old], s->r->values + v);
    }
    take(s->r, s->r->used[CLASS_INTEGER][reg], s->r->values + v);
    return 1;
  }
  w->places[v] = old;
  for (uint32_t n = end; n-- > first;) {
    set_needs(s, s->uses[n], before[n - first]);
  }
  return 0;
}

/* From a call on, its result is in these registers until a step takes it. */
static void reserve_results(Spare *s) {
  uint32_t from = 0;
  for (uint32_t i = 0; i < s->w->step_count; i++) {
    const MachineStep *p = s->w->steps + i;
    if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE) {
      from = 2 * i + 1;
    }
    if (IS_FIXED(p->x) && p->x - V_FIXED < SPARE && p->type < MT_F32) {
      Range range = {.start = from, .end = 2 * i + 1};
      for (uint32_t word = range.start / 64; word <= (range.end - 1) / 64; word++) {
        s->reserved[p->x - V_FIXED][word] |= bits_of(word, range.start, range.end);
      }
    }
  }
}

void machine_spare(Registers *r, const uint32_t *values, size_t count) {
  MachineWork *w = r->w;
  Spare s = {.r = r, .w = w, .needs = RAW(r->m, Needs, w->step_count + 1)};
  for (unsigned reg = 0; reg < SPARE; reg++) {
    s.needed[reg] = NEW(r->m, uint64_t, w->step_count / 64 + 1);
    s.reserved[reg] = NEW(r->m, uint64_t, r->words);
  }
  for (uint32_t i = 0; i < w->step_count; i++) {
    set_needs(&s, i, needs_of(&s, w->steps + i));
  }
  find_uses(&s);
  reserve_results(&s);
  for (size_t k = 0; k < count; k++) {
    uint32_t v = values[k];
    const Value *value = r->values + v;
    if (value->same != v || value->pinned || value->first == V_NONE ||
        w->pieces[v].is_home || w->f->types[v] >= MT_F32 ||
        !is_free(r, r->calls, value)) {
      continue;
    }
    if (value->wish < SPARE && try_spare(&s, v, value->wish)) {
      continue;
    }
    if (value->partner != V_NONE) {
      uint32_t there = w->places[value_for(r, value->partner)];
      if (there < SPARE && try_spare(&s, v, there)) {
        continue;
      }
    }
    uint32_t place = w->places[v];
    if (place >= AT_FRAME || (KEPT_REGISTERS >> place & 1)) {
      (void)(try_spare(&s, v, RCX) || try_spare(&s, v, RDX) || try_spare(&s, v, RAX));
    }
  }
}
