/* The blocks of the steps, the loops among them, and how often each block runs. */
#include "registers.h"

enum {
  TURNS = 8,            /* the guess for a loop */
  MOST_WEIGHT = 1 << 23 /* of a block */
};

int machine_ends_block(const MachineStep *p) {
  return p->kind == K_JUMP || p->kind == K_BRANCH || p->kind == K_RETURN ||
         p->kind == K_TABLE || p->kind == K_TRAP || p->kind == K_SWITCH_STACK ||
         ((p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE) &&
          (p->flags & STEP_NEVER));
}

/* ---------- loops ---------- */

static uint32_t order(const Registers *r, MachineFlow *flow, uint32_t *sorted) {
  uint32_t edges = 0;
  flow->blocks = NEW(r->m, MachineBlock, flow->count + (size_t)1);
  for (uint32_t k = 0; k < flow->count; k++) {
    flow->blocks[k].next = r->blocks[k].next;
    flow->blocks[k].next_count = r->blocks[k].next_count;
    edges += r->blocks[k].next_count;
  }
  flow->edges = NEW(r->m, uint32_t, 2 * (size_t)edges + 1);
  memcpy(flow->edges, r->edges, edges * sizeof *flow->edges);
  return machine_order(r->m, flow, sorted);
}

static int by_size(const void *a, const void *b) {
  const MachineLoop *x = a, *y = b;
  if (x->size != y->size) {
    return x->size < y->size ? 1 : -1;
  }
  return (x->head > y->head) - (x->head < y->head);
}

/* All loops with one way in, which is where a jump goes back to. */
static void find_loops(const Registers *r, const MachineFlow *flow) {
  MachineWork *w = r->w;
  MachineMemory *m = r->m;
  uint32_t blocks = flow->count, words = blocks / 64 + 1, heads = 0;
  char *is_head = NEW(m, char, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; e < flow->blocks[k].next_count && flow->blocks[k].order; e++) {
      uint32_t to = flow->edges[flow->blocks[k].next + e];
      if (!is_head[to] && machine_dominates(flow, to, k)) {
        is_head[to] = 1;
        heads++;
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
  uint32_t *list = RAW(m, uint32_t, blocks + (size_t)1);
  for (uint32_t head = 0; head < blocks; head++) {
    if (!is_head[head]) {
      continue;
    }
    MachineLoop *loop = w->loops + w->loop_count++;
    *loop = (MachineLoop){
        .head = head, .outer = V_NONE, .size = 1, .blocks = NEW(m, uint64_t, words)};
    set_bit(loop->blocks, head);
    uint32_t count = 0;
    list[count++] = head;
    while (count) {
      uint32_t k = list[--count];
      const MachineBlock *b = flow->blocks + k;
      for (uint32_t e = 0; e < b->before_count; e++) {
        uint32_t from = flow->edges[b->before + e];
        if (flow->blocks[from].order && !has_bit(loop->blocks, from) &&
            machine_dominates(flow, head, from)) {
          set_bit(loop->blocks, from);
          loop->size++;
          list[count++] = from;
        }
      }
    }
  }
  qsort(w->loops, w->loop_count, sizeof *w->loops, by_size);
  w->block_loop = NEW(m, uint32_t, blocks + (size_t)1);
  for (uint32_t n = 1; n < w->loop_count; n++) {
    w->loops[n].outer = w->block_loop[w->loops[n].head];
    for (uint32_t k = 0; k < blocks; k++) {
      if (has_bit(w->loops[n].blocks, k)) {
        w->block_loop[k] = n;
      }
    }
  }
}

/* ---------- how often blocks run ---------- */

/* What the way to block TO gets of 16 parts of what comes to K, compared with OTHER.
 * Most programs test for what is rare: equality, or a reason to return early. */
static uint32_t share_of(const Registers *r, uint32_t k, uint32_t to, uint32_t other) {
  const MachineStep *steps = r->w->steps;
  const Block *way = r->blocks + to, *rest = r->blocks + other;
  if (way->cold != rest->cold) {
    return way->cold ? 0 : 16;
  }
  const uint64_t *loop = r->w->loops[r->w->block_loop[k]].blocks;
  if (has_bit(loop, to) != has_bit(loop, other)) {
    return has_bit(loop, to) ? 16 - 16 / TURNS : 16 / TURNS;
  }
  uint32_t share = 8;
  const MachineStep *branch = steps + r->blocks[k].end - 1;
  if (branch->type < MT_F32 && (branch->detail == MC_EQ || branch->detail == MC_NE)) {
    int is_first = to == r->edges[r->blocks[k].next];
    share = (branch->detail == MC_EQ) == is_first ? 5 : 11;
  }
  int returns = steps[way->end - 1].kind == K_RETURN;
  int other_returns = steps[rest->end - 1].kind == K_RETURN;
  if (returns != other_returns) {
    share = returns ? share / 2 : 16 - (16 - share) / 2;
  }
  return share;
}

/* The weight of each block: how often it runs, ONCE for once in each call. */
static void estimate(const Registers *r, const uint32_t *sorted, uint32_t reached) {
  MachineWork *w = r->w;
  uint32_t blocks = r->block_count;
  uint64_t *flow = NEW(r->m, uint64_t, blocks + (size_t)1);
  char *done = NEW(r->m, char, blocks + (size_t)1);
  w->weights = NEW(r->m, uint32_t, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    w->weights[k] = 1;
  }
  flow[0] = (uint64_t)ONCE << 8;
  for (uint32_t n = 0; n < reached; n++) {
    uint32_t k = sorted[n];
    const Block *b = r->blocks + k;
    done[k] = 1;
    flow[k] *= w->loops[w->block_loop[k]].head == k ? TURNS : 1;
    if (flow[k] > (uint64_t)MOST_WEIGHT << 8) {
      flow[k] = (uint64_t)MOST_WEIGHT << 8;
    }
    if (!b->cold && flow[k] >> 8 > 1) {
      w->weights[k] = (uint32_t)(flow[k] >> 8);
    }
    const uint32_t *next = r->edges + b->next;
    for (uint32_t e = 0; e < b->next_count; e++) {
      uint64_t part = flow[k] / b->next_count;
      if (b->next_count == 2) {
        part = flow[k] / 16 * share_of(r, k, next[e], next[!e]);
      }
      flow[next[e]] += done[next[e]] ? 0 : part;
    }
  }
}

/* ---------- blocks ---------- */

void machine_find_blocks(Registers *r) {
  MachineWork *w = r->w;
  uint32_t steps = (uint32_t)w->step_count, blocks = 0;
  uint32_t *label_block = NEW(r->m, uint32_t, w->label_count + (size_t)1);
  for (uint32_t i = 0; i < steps; i++) {
    int starts =
        !i || w->steps[i].kind == S_LABEL || machine_ends_block(w->steps + i - 1);
    blocks += (uint32_t)starts;
    if (w->steps[i].kind == S_LABEL) {
      label_block[w->steps[i].target] = blocks - 1;
    }
  }
  r->blocks = NEW(r->m, Block, blocks + (size_t)1);
  r->edges = NEW(r->m, uint32_t, 2 * (size_t)blocks + w->table_count + 2);
  r->block_count = blocks;
  uint32_t used = 0;
  for (uint32_t k = 0, i = 0; k < blocks; k++) {
    Block *b = r->blocks + k;
    b->first = i++;
    while (i < steps && w->steps[i].kind != S_LABEL &&
           !machine_ends_block(w->steps + i - 1)) {
      i++;
    }
    b->end = i;
    const MachineStep *last = w->steps + i - 1;
    b->next = used;
    if (last->kind == K_JUMP) {
      r->edges[used++] = label_block[last->target];
    } else if (last->kind == K_BRANCH) {
      r->edges[used++] = label_block[last->target];
      r->edges[used++] = label_block[last->other];
    } else if (last->kind == K_TABLE) {
      MachineMoves table = w->tables[last->other];
      for (uint32_t n = 0; n < table.count; n++) {
        r->edges[used++] = label_block[w->table_labels[table.first + n]];
      }
    } else if (!machine_ends_block(last) && k + 1 < blocks) {
      r->edges[used++] = k + 1;
    }
    b->next_count = used - b->next;
    b->cold = last->kind == K_TRAP ||
              (machine_ends_block(last) && (last->flags & STEP_NEVER) &&
               (last->kind == K_CALL_SYMBOL || last->kind == K_CALL_VALUE));
  }
  /* What only leads to cold blocks is cold too. */
  for (uint32_t k = blocks; k-- > 0;) {
    Block *b = r->blocks + k;
    int cold = b->next_count != 0;
    for (uint32_t e = 0; e < b->next_count; e++) {
      cold &= r->blocks[r->edges[b->next + e]].cold;
    }
    b->cold |= (unsigned char)cold;
  }
  if (!w->weights) {
    MachineFlow flow = {.count = blocks};
    uint32_t *sorted = NEW(r->m, uint32_t, blocks + (size_t)1);
    uint32_t reached = order(r, &flow, sorted);
    find_loops(r, &flow);
    estimate(r, sorted, reached);
  }
  for (uint32_t k = 0; k < blocks; k++) {
    r->blocks[k].weight = w->weights[k];
  }
}
