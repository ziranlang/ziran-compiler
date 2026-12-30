/* Cuts values that found no register into pieces: for the whole function, for a loop,
 * or for the steps of a block between two calls. The value itself then lives in the
 * frame, its home. What a piece writes goes there at once, so that the home always
 * holds the value, and what it reads comes from there: at the beginning and after each
 * call. A piece that finds no register either is cut again or shares the home, which
 * makes the moves between them disappear. */
#include "registers.h"

enum { NOT_CUT, CUT_ALL, CUT_LOOPS };

typedef struct {
  uint32_t value, loop, piece;
} LoopPiece;

/* How often a block reads a value that is cut. */
typedef struct {
  uint32_t block, reads;
  uint32_t next; /* of the same value, plus one */
} Reads;

/* Somebody needs the value after a call, and before the next one. The reload is after
 * the call, or behind the loop around it if nothing in there reads the value. */
typedef struct {
  uint32_t value, block;
  uint32_t next; /* of the same value, plus one */
  uint32_t here; /* the next one at the same place, plus one */
} Reload;

typedef struct {
  Registers *r;
  MachineWork *w;
  MachineMemory *m;
  uint32_t count;       /* of values before this pass */
  uint32_t *instead;    /* the value to use in the place of each */
  char *cut;            /* NOT_CUT and so on, of homes */
  uint32_t *block_loop; /* the innermost loop around each block, or V_NONE */
  LoopPiece *failed;    /* pieces that found no register */
  size_t failed_count;
  LoopPiece *made;
  size_t made_count, made_capacity;
  Reads *reads;
  size_t read_count, read_capacity;
  uint32_t *first_reads; /* of each value, plus one */
  uint32_t *steps;       /* the ones that use a value that is cut, and calls */
  uint32_t *first_step;  /* of each block in STEPS */
  int is_used;           /* by the present step */
  /* Which calls a value has to be read again after, if a piece stands for it there */
  uint32_t numbers; /* of the values that are cut */
  uint32_t *number; /* of each value plus one */
  uint32_t *value_of;
  Reload *reloads;
  size_t reload_count, reload_capacity;
  uint32_t *first_reload; /* of each value plus one */
  uint32_t *call_reload;  /* of each step plus one */
  uint32_t *exit_reload;  /* at the start of each block, plus one */
  uint64_t *unread;       /* for each loop with calls: the values that it never reads */
  uint32_t *now;          /* the piece that stands for each value here, or V_NONE */
  /* The part of a block between two calls */
  uint32_t part;
  uint32_t *part_of, *part_reads, *part_piece;
  char *part_starts_with_write;
  MachineStep *out;
  size_t out_count, out_capacity;
  unsigned round;
} Split;

/* ---------- loops ---------- */

static int by_size(const void *a, const void *b) {
  const MachineLoop *x = a, *y = b;
  if (x->size != y->size) {
    return x->size < y->size ? 1 : -1;
  }
  return (x->head > y->head) - (x->head < y->head);
}

static int is_call(const MachineStep *p) {
  return p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE;
}

/* All loops with one way in, the largest first. */
static void find_loops(MachineWork *w, const Registers *r) {
  MachineMemory *m = w->memory;
  uint32_t blocks = r->block_count, words = blocks / 64 + 1, heads = 0;
  uint32_t *loop_of = NEW(m, uint32_t, blocks + (size_t)1); /* by head, plus one */
  uint32_t *before = NEW(m, uint32_t, blocks + (size_t)2), edges = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; e < r->blocks[k].next_count; e++) {
      uint32_t to = r->edges[r->blocks[k].next + e];
      before[to + 1]++;
      edges++;
      if (to <= k && !loop_of[to]) {
        loop_of[to] = ++heads;
      }
    }
  }
  w->loops = NEW(m, MachineLoop, heads + (size_t)1);
  w->loops[0] = (MachineLoop){.head = V_NONE,
                              .outer = V_NONE,
                              .size = UINT32_MAX,
                              .blocks = NEW(m, uint64_t, words)};
  memset(w->loops[0].blocks, 0xff, words * sizeof *w->loops[0].blocks);
  w->loop_count = 1;
  uint32_t *from = NEW(m, uint32_t, edges + (size_t)1);
  uint32_t *used = NEW(m, uint32_t, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    before[k + 1] += before[k];
  }
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; e < r->blocks[k].next_count; e++) {
      uint32_t to = r->edges[r->blocks[k].next + e];
      from[before[to] + used[to]++] = k;
    }
  }
  uint32_t *list = NEW(m, uint32_t, blocks + (size_t)1);
  for (uint32_t head = 0; head < blocks; head++) {
    if (!loop_of[head]) {
      continue;
    }
    MachineLoop loop = {
        .head = head, .outer = V_NONE, .size = 1, .blocks = NEW(m, uint64_t, words)};
    uint32_t count = 0;
    set_bit(loop.blocks, head);
    for (uint32_t e = before[head]; e < before[head + 1]; e++) {
      if (from[e] >= head && !has_bit(loop.blocks, from[e])) {
        set_bit(loop.blocks, from[e]);
        list[count++] = from[e];
      }
    }
    while (count) {
      uint32_t k = list[--count];
      loop.size++;
      for (uint32_t e = before[k]; e < before[k + 1]; e++) {
        if (!has_bit(loop.blocks, from[e])) {
          set_bit(loop.blocks, from[e]);
          list[count++] = from[e];
        }
      }
    }
    if (head && has_bit(loop.blocks, 0)) {
      continue; /* It has another way in. */
    }
    w->loops[w->loop_count++] = loop;
  }
  qsort(w->loops, w->loop_count, sizeof *w->loops, by_size);
  for (uint32_t k = 0; k < w->loop_count; k++) {
    for (uint32_t n = k; n-- > 0;) {
      if (has_bit(w->loops[n].blocks, w->loops[k].head)) {
        w->loops[k].outer = n;
        break;
      }
    }
  }
}

/* ---------- which values are cut ---------- */

static int is_alive_before(const Registers *r, uint32_t block, uint32_t value) {
  uint32_t n = r->dense[value];
  return n && has_bit(r->alive + (size_t)block * r->words_alive, n - 1);
}

/* What the class of values that shares the place of ROOT is called from now on: one
 * name for each type. */
static void name_class(Split *s, uint32_t *names, uint32_t value, uint32_t root) {
  const unsigned char *types = s->w->f->types;
  uint32_t *name = names + (size_t)MT_V128 * root + types[value] - 1;
  if (!*name) {
    *name = value + 1;
    s->w->pieces[value].is_home = 1;
    s->cut[value] = CUT_ALL;
  }
  s->instead[value] = *name - 1;
}

static int find_cut(Split *s) {
  const Registers *r = s->r;
  MachineWork *w = s->w;
  int any = 0;
  uint32_t *names = NULL;
  for (uint32_t v = 0; v < s->count; v++) {
    s->instead[v] = v;
  }
  for (uint32_t v = 0; v < s->count; v++) {
    const Value *value = r->values + v;
    uint32_t root = value_for(r, v);
    if (value->first == V_NONE && root == v) {
      continue;
    }
    const MachinePiece *piece = w->pieces + v;
    if (piece->home != V_NONE) {
      if (root != v && piece->loop != V_NONE) {
        s->failed[s->failed_count++] = (LoopPiece){piece->home, piece->loop, v};
        s->instead[v] = piece->home;
        s->cut[piece->home] = CUT_LOOPS;
        any = 1;
      }
    } else if (!piece->is_home && w->places[root] >= AT_FRAME &&
               w->places[root] != AT_NONE) {
      names = names ? names : NEW(s->m, uint32_t, (size_t)MT_V128 *(s->count + 1));
      name_class(s, names, v, root);
      any = 1;
    }
  }
  return any;
}

/* The loop piece of VALUE around block K that failed, or V_NONE. */
static const LoopPiece *failed_at(const Split *s, uint32_t value, uint32_t k) {
  for (size_t n = 0; n < s->failed_count; n++) {
    const LoopPiece *p = s->failed + n;
    if (p->value == value && has_bit(s->w->loops[p->loop].blocks, k)) {
      return p;
    }
  }
  return NULL;
}

/* Whether the parts of block K get pieces for VALUE in this round. */
static int is_cut_here(const Split *s, uint32_t value, uint32_t k) {
  return s->cut[value] == CUT_ALL ||
         (s->cut[value] == CUT_LOOPS && failed_at(s, value, k));
}

static uint32_t new_piece(Split *s, uint32_t home, uint32_t loop) {
  uint32_t v = machine_piece(s->w, home);
  s->w->pieces[v] =
      (MachinePiece){.home = home, .loop = loop, .round = (unsigned char)s->round};
  return v;
}

/* ---------- pieces for loops ---------- */

typedef struct {
  Split *s;
  uint32_t block;
} Use;

/* A move between a value and a piece of it that failed. */
static int is_gone(const Split *s, const MachineStep *p) {
  return p->kind == K_MOVE && IS_VALUE(p->to) && IS_VALUE(p->x) && p->to < s->count &&
         p->x < s->count && s->instead[p->to] == s->instead[p->x];
}

static void note_use(void *data, uint32_t reg, uint32_t reads) {
  const Use *use = data;
  Split *s = use->s;
  uint32_t v = reg < s->count ? s->instead[reg] : reg;
  if (v >= s->count || !is_cut_here(s, v, use->block)) {
    return;
  }
  s->is_used = 1;
  uint32_t last = s->first_reads[v];
  if (!last || s->reads[last - 1].block != use->block) {
    s->reads = machine_longer(s->m, s->reads, s->read_count, &s->read_capacity,
                              sizeof *s->reads);
    s->reads[s->read_count] = (Reads){.block = use->block, .next = last};
    last = s->first_reads[v] = (uint32_t)++s->read_count;
  }
  s->reads[last - 1].reads += reads;
}

static void note_read(void *data, uint32_t reg) {
  note_use(data, reg, 1);
}

static void note_write(void *data, uint32_t reg) {
  note_use(data, reg, 0);
}

static void find_uses(Split *s) {
  const MachineWork *w = s->w;
  const Registers *r = s->r;
  uint32_t count = 0;
  s->first_reads = NEW(s->m, uint32_t, s->count + (size_t)1);
  s->steps = RAW(s->m, uint32_t, w->step_count + 1);
  s->first_step = NEW(s->m, uint32_t, r->block_count + (size_t)1);
  Use use = {.s = s};
  for (use.block = 0; use.block < r->block_count; use.block++) {
    for (uint32_t i = r->blocks[use.block].first; i < r->blocks[use.block].end; i++) {
      const MachineStep *p = w->steps + i;
      if (p->kind == K_NOTHING || is_gone(s, p)) {
        continue;
      }
      s->is_used = is_call(p);
      machine_step_reads(w, p, note_read, &use);
      machine_step_writes(w, p, note_write, &use);
      s->steps[count] = i;
      count += (uint32_t)s->is_used;
    }
    s->first_step[use.block + 1] = count;
  }
}

/* ---------- reloads ---------- */

typedef struct {
  Split *s;
  uint32_t block;
  uint64_t *needed;
  int writes;
} Needs;

static void need(void *data, uint32_t reg) {
  const Needs *n = data;
  Split *s = n->s;
  uint32_t v = reg < s->count ? s->instead[reg] : reg;
  if (v < s->count && s->number[v] && is_cut_here(s, v, n->block)) {
    uint32_t bit = s->number[v] - 1;
    if (n->writes) {
      n->needed[bit / 64] &= ~(UINT64_C(1) << bit % 64);
    } else {
      set_bit(n->needed, bit);
    }
  }
}

static void add_reload(Split *s, uint32_t v, uint32_t k, uint32_t *here) {
  s->reloads = machine_longer(s->m, s->reloads, s->reload_count, &s->reload_capacity,
                              sizeof *s->reloads);
  s->reloads[s->reload_count++] =
      (Reload){.value = v, .block = k, .next = s->first_reload[v], .here = *here};
  s->first_reload[v] = *here = (uint32_t)s->reload_count;
}

/* Goes back through block K. NEEDED is what needs a reload after it, then before it. */
static void go_back(Split *s, uint32_t k, uint64_t *needed, uint32_t words, int note) {
  MachineWork *w = s->w;
  Needs needs = {.s = s, .block = k, .needed = needed};
  for (uint32_t at = s->first_step[k + 1]; at-- > s->first_step[k];) {
    uint32_t i = s->steps[at];
    const MachineStep *p = w->steps + i;
    needs.writes = 1;
    machine_step_writes(w, p, need, &needs);
    if (is_call(p)) {
      for (uint32_t n = 0; n < words; n++) {
        for (uint64_t bits = note ? needed[n] : 0; bits; bits &= bits - 1) {
          uint32_t v = s->value_of[64 * n + lowest_bit(bits)];
          add_reload(s, v, k, s->call_reload + i);
        }
        needed[n] = 0;
      }
    }
    needs.writes = 0;
    machine_step_reads(w, p, need, &needs);
  }
}

/* For each loop with calls the values that it does not read. */
static void find_unread(Split *s, uint32_t words) {
  const MachineWork *w = s->w;
  s->unread = NEW(s->m, uint64_t, (size_t)w->loop_count *words + 1);
  for (uint32_t k = 0; k < s->r->block_count; k++) {
    int calls = 0;
    for (uint32_t at = s->first_step[k]; at < s->first_step[k + 1] && !calls; at++) {
      calls = is_call(w->steps + s->steps[at]);
    }
    for (uint32_t loop = calls ? s->block_loop[k] : V_NONE; loop != V_NONE;
         loop = w->loops[loop].outer) {
      memset(s->unread + (size_t)loop * words, 0xff, words * sizeof *s->unread);
    }
  }
  for (uint32_t n = 0; n < s->numbers; n++) {
    for (uint32_t i = s->first_reads[s->value_of[n]]; i; i = s->reads[i - 1].next) {
      for (uint32_t loop = s->reads[i - 1].reads ? s->block_loop[s->reads[i - 1].block]
                                                 : V_NONE;
           loop != V_NONE; loop = w->loops[loop].outer) {
        s->unread[(size_t)loop * words + n / 64] &= ~(UINT64_C(1) << n % 64);
      }
    }
  }
}

/* What needs a reload after block K, from what does BEFORE each block. */
static void need_after(Split *s, uint32_t k, const uint64_t *before, uint32_t words,
                       int note, uint64_t *now) {
  const Registers *r = s->r;
  const Block *b = r->blocks + k;
  memset(now, 0, words * sizeof *now);
  for (uint32_t e = 0; e < b->next_count; e++) {
    uint32_t to = r->edges[b->next + e];
    const uint64_t *next = before + (size_t)to * words;
    int leaves = r->blocks[to].weight < b->weight;
    for (uint32_t n = 0; n < words; n++) {
      uint64_t here = 0;
      for (uint32_t loop = leaves ? s->block_loop[k] : V_NONE;
           loop != V_NONE && !has_bit(s->w->loops[loop].blocks, to);
           loop = s->w->loops[loop].outer) {
        here |= next[n] & s->unread[(size_t)loop * words + n];
      }
      now[n] |= next[n] & ~here;
      for (; note && here; here &= here - 1) {
        uint32_t v = s->value_of[64 * n + lowest_bit(here)], at = s->exit_reload[to];
        while (at && s->reloads[at - 1].value != v) {
          at = s->reloads[at - 1].here;
        }
        if (!at) {
          add_reload(s, v, to, s->exit_reload + to);
        }
      }
    }
  }
}

static void find_reloads(Split *s) {
  uint32_t blocks = s->r->block_count;
  for (uint32_t v = 0; v < s->count; v++) {
    if (s->cut[v]) {
      s->value_of[s->numbers] = v;
      s->number[v] = ++s->numbers;
    }
  }
  uint32_t words = (s->numbers + 63) / 64;
  uint64_t *before = NEW(s->m, uint64_t, (size_t)blocks *words + 1);
  uint64_t *now = NEW(s->m, uint64_t, words + (size_t)1);
  find_unread(s, words);
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = blocks; k-- > 0;) {
      need_after(s, k, before, words, 0, now);
      go_back(s, k, now, words, 0);
      if (memcmp(now, before + (size_t)k * words, words * sizeof *now)) {
        memcpy(before + (size_t)k * words, now, words * sizeof *now);
        changed = 1;
      }
    }
  }
  for (uint32_t k = 0; k < blocks; k++) {
    need_after(s, k, before, words, 1, now);
    go_back(s, k, now, words, 1);
  }
}

/* Whether a piece of V for this loop saves more reads than it needs reloads. */
static int is_worth_it(const Split *s, uint32_t v, uint32_t which) {
  const MachineLoop *loop = s->w->loops + which;
  uint64_t gain = 0, cost = 0;
  for (uint32_t n = s->first_reads[v]; n; n = s->reads[n - 1].next) {
    if (has_bit(loop->blocks, s->reads[n - 1].block)) {
      gain +=
          (uint64_t)s->reads[n - 1].reads * s->r->blocks[s->reads[n - 1].block].weight;
    }
  }
  for (uint32_t n = s->first_reload[v]; n; n = s->reloads[n - 1].next) {
    if (has_bit(loop->blocks, s->reloads[n - 1].block)) {
      cost += s->r->blocks[s->reloads[n - 1].block].weight;
    }
  }
  cost += loop->head == V_NONE ? 0 : s->r->blocks[loop->head].weight / 8;
  return gain > cost;
}

/* Whether V has its value when the loop begins, rather than in each turn. */
static int comes_in(const Split *s, uint32_t v, const LoopPiece *failed,
                    uint32_t which) {
  uint32_t head = s->w->loops[which].head;
  if (head == V_NONE || is_alive_before(s->r, head, v) ||
      (failed && is_alive_before(s->r, head, failed->piece))) {
    return 1;
  }
  if (s->cut[v] == CUT_ALL) {
    for (uint32_t other = 0; other < s->count; other++) {
      if (s->instead[other] == v && is_alive_before(s->r, head, other)) {
        return 1;
      }
    }
  }
  return 0;
}

/* Makes a piece of V for the largest loop around block K that is worth it. */
static void make_loop_piece(Split *s, uint32_t v, uint32_t k) {
  const LoopPiece *failed = s->cut[v] == CUT_LOOPS ? failed_at(s, v, k) : NULL;
  uint32_t inside = failed ? failed->loop : V_NONE, found = V_NONE;
  for (uint32_t loop = s->block_loop[k]; loop != inside;
       loop = s->w->loops[loop].outer) {
    int is_made = 0;
    for (size_t n = 0; n < s->made_count; n++) {
      is_made |= s->made[n].value == v && s->made[n].loop == loop;
    }
    if (is_made) {
      return;
    }
    if (is_worth_it(s, v, loop) && comes_in(s, v, failed, loop)) {
      found = loop;
    }
  }
  if (found == V_NONE) {
    return;
  }
  s->made =
      machine_longer(s->m, s->made, s->made_count, &s->made_capacity, sizeof *s->made);
  s->made[s->made_count++] = (LoopPiece){v, found, new_piece(s, v, found)};
}

/* A larger loop may turn out worth it after a smaller one within it was made. */
static void drop_inner_pieces(Split *s) {
  size_t kept = 0;
  for (size_t n = 0; n < s->made_count; n++) {
    int is_inner = 0;
    for (size_t other = 0; other < s->made_count && !is_inner; other++) {
      is_inner = other != n && s->made[other].value == s->made[n].value &&
                 s->made[other].loop < s->made[n].loop &&
                 has_bit(s->w->loops[s->made[other].loop].blocks,
                         s->w->loops[s->made[n].loop].head);
    }
    if (!is_inner) {
      s->made[kept++] = s->made[n];
    }
  }
  s->made_count = kept;
}

/* ---------- writing the steps ---------- */

static MachineStep *put(Split *s, MachineStep step) {
  s->out = machine_longer(s->m, s->out, s->out_count, &s->out_capacity, sizeof *s->out);
  s->out[s->out_count] = step;
  return s->out + s->out_count++;
}

static void put_move(Split *s, uint32_t to, uint32_t from, uint32_t line) {
  unsigned char type = s->w->f->types[to];
  put(s, (MachineStep){.kind = K_MOVE,
                       .type = type,
                       .result = type,
                       .to = to,
                       .to2 = V_NONE,
                       .x = from,
                       .y = V_NONE,
                       .base = V_NONE,
                       .index = V_NONE,
                       .line = line});
}

typedef struct {
  Split *s;
  uint32_t block;
  int writes;
} Count;

static void count_use(void *data, uint32_t reg) {
  const Count *c = data;
  Split *s = c->s;
  uint32_t v = reg < s->count ? s->instead[reg] : reg;
  if (v >= s->count || !s->cut[v] || s->now[v] != V_NONE) {
    return;
  }
  if (s->part_of[v] != s->part) {
    s->part_of[v] = s->part;
    s->part_reads[v] = 0;
    s->part_piece[v] = V_NONE;
    s->part_starts_with_write[v] = (char)c->writes;
  }
  s->part_reads[v] += !c->writes;
}

/* Counts the uses up to the next call, from step I of block K. */
static void begin_part(Split *s, uint32_t k, uint32_t i) {
  Count count = {.s = s, .block = k};
  s->part++;
  for (; i < s->r->blocks[k].end; i++) {
    const MachineStep *p = s->w->steps + i;
    if (is_gone(s, p)) {
      continue;
    }
    count.writes = 0;
    machine_step_reads(s->w, p, count_use, &count);
    if (is_call(p)) {
      break;
    }
    count.writes = 1;
    machine_step_writes(s->w, p, count_use, &count);
  }
}

/* What stands for V in a step of block K that reads it, or writes it. */
static uint32_t piece_for(Split *s, uint32_t k, uint32_t v, int writes, uint32_t line) {
  if (!IS_VALUE(v) || v >= s->count) {
    return v;
  }
  v = s->instead[v];
  if (!s->cut[v]) {
    return v;
  }
  if (s->now[v] != V_NONE) {
    return s->now[v];
  }
  if (s->part_of[v] != s->part ||
      s->part_reads[v] < (s->part_starts_with_write[v] ? 1u : 2u) ||
      !is_cut_here(s, v, k)) {
    return v;
  }
  if (s->part_piece[v] == V_NONE) {
    s->part_piece[v] = new_piece(s, v, V_NONE);
    if (!writes) {
      put_move(s, s->part_piece[v], v, line);
    }
  }
  return s->part_piece[v];
}

/* Fills the pieces of the loops that begin after block K. */
static void enter_loops(Split *s, uint32_t k, uint32_t line) {
  const Block *b = s->r->blocks + k;
  for (size_t n = 0; n < s->made_count; n++) {
    const LoopPiece *p = s->made + n;
    const MachineLoop *loop = s->w->loops + p->loop;
    if (has_bit(loop->blocks, k)) {
      continue;
    }
    for (uint32_t e = 0; e < b->next_count; e++) {
      if (s->r->edges[b->next + e] == loop->head) {
        uint32_t from = piece_for(s, k, p->value, 0, line);
        put_move(s, p->piece, from, line);
        break;
      }
    }
  }
}

/* Writes the reloads of one place, from N on. */
static void reload(Split *s, uint32_t n, uint32_t line) {
  for (; n; n = s->reloads[n - 1].here) {
    uint32_t v = s->reloads[n - 1].value;
    if (s->now[v] != V_NONE) {
      put_move(s, s->now[v], v, line);
    }
  }
}

static void rewrite_step(Split *s, uint32_t k, MachineStep p) {
  MachineWork *w = s->w;
  p.x = piece_for(s, k, p.x, 0, p.line);
  p.y = piece_for(s, k, p.y, 0, p.line);
  p.base = piece_for(s, k, p.base, 0, p.line);
  p.index = piece_for(s, k, p.index, 0, p.line);
  uint32_t homes[2] = {V_NONE, V_NONE}, to[2] = {p.to, p.to2};
  if (is_call(&p) || p.kind == K_RETURN) {
    for (uint32_t n = 0; n < w->groups[p.other].count; n++) {
      MachineMove *move = w->moves + w->groups[p.other].first + n;
      move->value = piece_for(s, k, move->value, 0, p.line);
    }
  }
  for (int n = 0; n < 2; n++) {
    if (!IS_VALUE(to[n])) {
      continue;
    }
    uint32_t home = to[n] < s->count ? s->instead[to[n]] : to[n];
    to[n] = piece_for(s, k, to[n], 1, p.line);
    homes[n] = to[n] == home ? V_NONE : home;
  }
  p.to = to[0];
  p.to2 = to[1];
  put(s, p);
  for (int n = 0; n < 2; n++) {
    if (homes[n] != V_NONE) {
      put_move(s, homes[n], to[n], p.line);
    }
  }
  if (p.kind == S_PARAMETERS) {
    for (uint32_t n = 0; n < w->groups[p.other].count; n++) {
      MachineMove *move = w->moves + w->groups[p.other].first + n;
      uint32_t home = s->instead[move->value];
      move->value = piece_for(s, k, move->value, 1, p.line);
      if (move->value != home) {
        put_move(s, home, move->value, p.line);
      }
    }
  }
}

static void rewrite_block(Split *s, uint32_t k) {
  const MachineWork *w = s->w;
  Block b = s->r->blocks[k];
  for (size_t n = 0; n < s->made_count; n++) {
    const LoopPiece *p = s->made + n;
    s->now[p->value] = has_bit(w->loops[p->loop].blocks, k) ? p->piece : V_NONE;
    /* The largest loops come first, and only one of a value is around a block. */
    for (size_t other = 0; other < n && s->now[p->value] == V_NONE; other++) {
      const LoopPiece *q = s->made + other;
      if (q->value == p->value && has_bit(w->loops[q->loop].blocks, k)) {
        s->now[p->value] = q->piece;
      }
    }
  }
  begin_part(s, k, b.first);
  for (uint32_t i = b.first; i < b.end; i++) {
    MachineStep p = w->steps[i];
    int last = i + 1 == b.end, ends = machine_ends_block(&p);
    if (i == b.first && p.kind != S_LABEL) {
      reload(s, s->exit_reload[k], p.line);
    }
    if (last && ends) {
      enter_loops(s, k, p.line);
    }
    if (p.kind != K_NOTHING && !is_gone(s, &p)) {
      rewrite_step(s, k, p);
    }
    if (i == b.first && p.kind == S_LABEL) {
      reload(s, s->exit_reload[k], p.line);
    }
    if (is_call(&p) && !(p.flags & STEP_NEVER)) {
      reload(s, s->call_reload[i], p.line);
      begin_part(s, k, i + 1);
    }
    if (last && !ends) {
      enter_loops(s, k, p.line);
    }
  }
}

int machine_split(Registers *r) {
  MachineWork *w = r->w;
  MachineMemory *m = r->m;
  Split s = {.r = r, .w = w, .m = m, .count = r->count};
  size_t values = r->count + (size_t)1;
  s.instead = NEW(m, uint32_t, values);
  s.cut = NEW(m, char, values);
  s.failed = RAW(m, LoopPiece, values);
  for (uint32_t v = 0; v < r->count; v++) {
    s.round = s.round > w->pieces[v].round ? s.round : w->pieces[v].round;
  }
  s.round++;
  if (!find_cut(&s)) {
    return 0;
  }
  if (!w->loop_count) {
    find_loops(w, r);
  }
  s.block_loop = NEW(m, uint32_t, r->block_count + (size_t)1);
  for (uint32_t n = 0; n < w->loop_count; n++) {
    for (uint32_t k = 0; k < r->block_count; k++) {
      if (has_bit(w->loops[n].blocks, k)) {
        s.block_loop[k] = n;
      }
    }
  }
  s.number = NEW(m, uint32_t, values);
  s.value_of = NEW(m, uint32_t, values);
  s.first_reload = NEW(m, uint32_t, values);
  s.call_reload = NEW(m, uint32_t, w->step_count + 1);
  s.exit_reload = NEW(m, uint32_t, r->block_count + (size_t)1);
  find_uses(&s);
  find_reloads(&s);
  for (uint32_t v = 0; v < s.count; v++) {
    for (uint32_t n = s.first_reads[v]; n; n = s.reads[n - 1].next) {
      make_loop_piece(&s, v, s.reads[n - 1].block);
    }
  }
  drop_inner_pieces(&s);
  s.now = NEW(m, uint32_t, values);
  memset(s.now, 0xff, values * sizeof *s.now);
  s.part_of = NEW(m, uint32_t, values);
  s.part_reads = NEW(m, uint32_t, values);
  s.part_piece = NEW(m, uint32_t, values);
  s.part_starts_with_write = NEW(m, char, values);
  s.out_capacity = w->step_count + w->step_count / 4 + 16;
  s.out = RAW(m, MachineStep, s.out_capacity);
  for (uint32_t k = 0; k < r->block_count; k++) {
    rewrite_block(&s, k);
  }
  w->steps = s.out;
  w->step_count = s.out_count;
  w->step_capacity = s.out_capacity;
  return 1;
}
