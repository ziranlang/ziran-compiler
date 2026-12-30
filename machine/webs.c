/* Prepares the values for giving out registers.
 *
 * Gives each independent part of a value its own name, so that it can have its own
 * register. A variable that a function uses for one thing after the other becomes as
 * many values as it has uses that nothing connects. */
#include "registers.h"

typedef struct {
  Registers *r;
  uint32_t *above; /* a node of the same part, or itself */
  uint32_t *name;  /* the value for each part plus one */
  uint32_t *now;   /* the node of each value at this place */
  uint32_t *owner; /* the part that keeps the name of each value plus one */
  uint32_t *base;  /* the nodes of what is alive before each block */
  uint32_t next;   /* the node of the next write */
  int renames;
} Webs;

static uint32_t part_of(Webs *w, uint32_t node) {
  while (w->above[node] != node) {
    node = w->above[node] = w->above[w->above[node]];
  }
  return node;
}

static void connect(Webs *w, uint32_t a, uint32_t b) {
  a = part_of(w, a);
  b = part_of(w, b);
  if (a < b) {
    w->above[b] = a;
  } else {
    w->above[a] = b;
  }
}

static uint32_t name_of(Webs *w, uint32_t value, uint32_t node) {
  MachineWork *work = w->r->w;
  uint32_t part = part_of(w, node);
  if (!w->name[part]) {
    if (!w->owner[value]) {
      w->owner[value] = part + 1;
      w->name[part] = value + 1;
    } else {
      w->name[part] = machine_piece(work, value) + 1;
    }
  }
  return w->name[part] - 1;
}

/* Homes keep their name, since pieces refer to them. */
static int is_fixed_name(const Webs *w, uint32_t value) {
  return !IS_VALUE(value) || w->r->w->pieces[value].is_home;
}

static void read_name(Webs *w, uint32_t *value) {
  if (w->renames && !is_fixed_name(w, *value)) {
    *value = name_of(w, *value, w->now[*value]);
  }
}

static void write_name(Webs *w, uint32_t *value) {
  if (!is_fixed_name(w, *value)) {
    uint32_t node = w->next++;
    w->now[*value] = node;
    if (w->renames) {
      *value = name_of(w, *value, node);
    }
  }
}

static void go_through(Webs *w) {
  Registers *r = w->r;
  MachineWork *work = r->w;
  uint32_t words = r->words_alive;
  for (uint32_t k = 0; k < r->block_count; k++) {
    const Block *b = r->blocks + k;
    uint32_t node = w->base[k];
    for (uint32_t n = 0; n < words; n++) {
      for (uint64_t bits = r->alive[(size_t)k * words + n]; bits; bits &= bits - 1) {
        w->now[r->value_of[64 * n + lowest_bit(bits)]] = node++;
      }
    }
    for (uint32_t i = b->first; i < b->end; i++) {
      MachineStep *p = work->steps + i;
      if (p->kind == K_NOTHING) {
        continue;
      }
      read_name(w, &p->x);
      read_name(w, &p->y);
      read_name(w, &p->base);
      read_name(w, &p->index);
      if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE || p->kind == K_RETURN) {
        for (uint32_t n = 0; n < work->groups[p->other].count; n++) {
          read_name(w, &work->moves[work->groups[p->other].first + n].value);
        }
      }
      write_name(w, &p->to);
      write_name(w, &p->to2);
      if (p->kind == S_PARAMETERS) {
        for (uint32_t n = 0; n < work->groups[p->other].count; n++) {
          write_name(w, &work->moves[work->groups[p->other].first + n].value);
        }
      }
    }
    for (uint32_t e = 0; e < b->next_count && !w->renames; e++) {
      uint32_t to = r->edges[b->next + e];
      node = w->base[to];
      for (uint32_t n = 0; n < words; n++) {
        for (uint64_t bits = r->alive[(size_t)to * words + n]; bits; bits &= bits - 1) {
          connect(w, node++, w->now[r->value_of[64 * n + lowest_bit(bits)]]);
        }
      }
    }
  }
}

/* ---------- copies ---------- */

typedef struct {
  uint32_t *copy;  /* the value that got each value last, plus one */
  uint32_t *of;    /* and the value that each one is a copy of, plus one */
  uint32_t *block; /* where that happened, plus one */
  uint32_t now;
} Copies;

static void read_copy(Copies *c, uint32_t *value) {
  if (IS_VALUE(*value) && c->block[*value] == c->now && c->copy[*value]) {
    *value = c->copy[*value] - 1;
  }
}

static void write_copy(void *data, uint32_t value) {
  Copies *c = data;
  if (!IS_VALUE(value) || c->block[value] != c->now) {
    return;
  }
  if (c->of[value]) {
    c->copy[c->of[value] - 1] = 0;
    c->of[value] = 0;
  }
  if (c->copy[value]) {
    c->of[c->copy[value] - 1] = 0;
    c->copy[value] = 0;
  }
}

static int is_alive_after(const Registers *r, uint32_t block, uint32_t value) {
  uint32_t n = r->dense[value];
  return n && has_bit(r->after + (size_t)block * r->words_alive, n - 1);
}

/* After `i = t` the rest of the block reads i, if t ends there. Then both can have the
 * same register, which turns `t = i + 1; i = t; if (t < n)` into one addition. */
void machine_use_copies(Registers *r) {
  MachineWork *w = r->w;
  const unsigned char *types = w->f->types;
  Copies c = {.copy = NEW(r->m, uint32_t, r->count + (size_t)1),
              .of = NEW(r->m, uint32_t, r->count + (size_t)1),
              .block = NEW(r->m, uint32_t, r->count + (size_t)1)};
  for (uint32_t k = 0; k < r->block_count; k++) {
    c.now = k + 1;
    for (uint32_t i = r->blocks[k].first; i < r->blocks[k].end; i++) {
      MachineStep *p = w->steps + i;
      if (p->kind == K_NOTHING) {
        continue;
      }
      read_copy(&c, &p->x);
      read_copy(&c, &p->y);
      read_copy(&c, &p->base);
      read_copy(&c, &p->index);
      if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE || p->kind == K_RETURN) {
        for (uint32_t n = 0; n < w->groups[p->other].count; n++) {
          read_copy(&c, &w->moves[w->groups[p->other].first + n].value);
        }
      }
      machine_step_writes(w, p, write_copy, &c);
      if (p->kind == K_MOVE && IS_VALUE(p->to) && IS_VALUE(p->x) && p->to != p->x &&
          types[p->to] == types[p->x] && !is_alive_after(r, k, p->x)) {
        for (int n = 0; n < 2; n++) {
          uint32_t v = n ? p->x : p->to;
          if (c.block[v] != c.now) {
            c.block[v] = c.now;
            c.copy[v] = c.of[v] = 0;
          }
        }
        c.copy[p->x] = p->to + 1;
        c.of[p->to] = p->x + 1;
      }
    }
  }
}

/* ---------- parts ---------- */

int machine_webs(Registers *r) {
  Webs w = {.r = r};
  uint32_t values = r->count, nodes = 0;
  w.base = NEW(r->m, uint32_t, r->block_count + (size_t)1);
  for (uint32_t k = 0; k < r->block_count; k++) {
    w.base[k] = nodes;
    for (uint32_t n = 0; n < r->words_alive; n++) {
      for (uint64_t bits = r->alive[(size_t)k * r->words_alive + n]; bits;
           bits &= bits - 1) {
        nodes++;
      }
    }
  }
  uint32_t first_write = nodes;
  for (size_t i = 0; i < r->w->step_count; i++) {
    const MachineStep *p = r->w->steps + i;
    nodes += 2 + (p->kind == S_PARAMETERS ? r->w->groups[p->other].count : 0);
  }
  w.above = NEW(r->m, uint32_t, nodes + (size_t)1);
  w.name = NEW(r->m, uint32_t, nodes + (size_t)1);
  w.now = NEW(r->m, uint32_t, values + (size_t)1);
  w.owner = NEW(r->m, uint32_t, values + (size_t)1);
  for (uint32_t n = 0; n < nodes; n++) {
    w.above[n] = n;
  }
  w.next = first_write;
  go_through(&w);
  w.next = first_write;
  w.renames = 1;
  go_through(&w);
  return r->w->f->register_count != values;
}
