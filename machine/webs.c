/* Prepares the values for giving out registers.
 *
 * Gives each independent part of a value its own name, so that it can have its own
 * register. A variable that a function uses for one thing after the other becomes as
 * many values as it has uses that nothing connects. */
#include "registers.h"

typedef struct {
  Registers *r;
  char *many;         /* values that more than one step writes */
  uint64_t *followed; /* the same for the ones that live in more than one block */
  uint32_t *value_of; /* the value of each node */
  uint32_t *above;    /* a node of the same part, or itself */
  uint32_t *name;     /* the value for each part plus one */
  uint32_t *now;      /* the node of each value at this place */
  uint32_t *base;     /* the nodes of what is alive before each block */
  uint32_t nodes;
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

/* The value that step P writes as its number N, or NULL if it writes fewer. */
static uint32_t *written(const Webs *w, MachineStep *p, uint32_t n) {
  if (p->kind == K_NOTHING) {
    return NULL;
  }
  if (n < 2) {
    return n ? &p->to2 : &p->to;
  }
  const MachineWork *work = w->r->w;
  if (p->kind != S_PARAMETERS || n - 2 >= work->groups[p->other].count) {
    return NULL;
  }
  return &work->moves[work->groups[p->other].first + n - 2].value;
}

/* Only values with two writes can have two parts. Homes keep their name, since pieces
 * refer to them. */
static size_t find_many(Webs *w) {
  Registers *r = w->r;
  size_t found = 0; /* writes that are not the first one */
  char *once = NEW(r->m, char, r->count + (size_t)1);
  for (size_t i = 0; i < r->w->step_count; i++) {
    const uint32_t *v;
    for (uint32_t n = 0; (v = written(w, r->w->steps + i, n)); n++) {
      if (IS_VALUE(*v)) {
        if (once[*v] && !r->w->pieces[*v].is_home) {
          w->many[*v] = 1;
          found++;
        }
        once[*v] = 1;
      }
    }
  }
  return found;
}

/* The next node, for VALUE. */
static uint32_t new_node(Webs *w, uint32_t value) {
  w->value_of[w->nodes] = value;
  w->above[w->nodes] = w->nodes;
  return w->nodes++;
}

/* Calls NEXT with each followed value that is alive before BLOCK, in one order. */
typedef void Alive(Webs *w, uint32_t value, uint32_t node);

static void each_alive(Webs *w, uint32_t block, Alive *next) {
  const Registers *r = w->r;
  const uint64_t *alive = r->alive + (size_t)block * r->words_alive;
  uint32_t node = w->base[block];
  for (uint32_t n = 0; n < r->words_alive; n++) {
    for (uint64_t bits = alive[n] & w->followed[n]; bits; bits &= bits - 1) {
      next(w, r->value_of[64 * n + lowest_bit(bits)], node++);
    }
  }
}

static void is_now(Webs *w, uint32_t value, uint32_t node) {
  w->now[value] = node;
}

static void comes_from(Webs *w, uint32_t value, uint32_t node) {
  connect(w, node, w->now[value]);
}

static void find_parts(Webs *w) {
  const Registers *r = w->r;
  for (uint32_t k = 0; k < r->block_count; k++) {
    const Block *b = r->blocks + k;
    each_alive(w, k, is_now);
    for (uint32_t i = b->first; i < b->end; i++) {
      const uint32_t *v;
      for (uint32_t n = 0; (v = written(w, r->w->steps + i, n)); n++) {
        if (IS_VALUE(*v) && w->many[*v]) {
          w->now[*v] = new_node(w, *v);
        }
      }
    }
    for (uint32_t e = 0; e < b->next_count; e++) {
      each_alive(w, r->edges[b->next + e], comes_from);
    }
  }
}

/* The first part of a value keeps its name. */
static int name_parts(Webs *w) {
  uint32_t *owner = NEW(w->r->m, uint32_t, w->r->count + (size_t)1);
  int renames = 0;
  for (uint32_t n = 0; n < w->nodes; n++) {
    uint32_t part = part_of(w, n), value = w->value_of[n];
    if (w->name[part]) {
      continue;
    }
    if (!owner[value]) {
      owner[value] = 1;
      w->name[part] = value + 1;
    } else {
      w->name[part] = machine_piece(w->r->w, value) + 1;
      renames = 1;
    }
  }
  return renames;
}

static void rename_read(Webs *w, uint32_t *value) {
  if (IS_VALUE(*value) && w->many[*value]) {
    *value = w->name[part_of(w, w->now[*value])] - 1;
  }
}

/* Goes the same way as find_parts, so the writes have the same nodes. */
static void rename_parts(Webs *w) {
  const Registers *r = w->r;
  MachineWork *work = r->w;
  for (uint32_t k = 0; k < r->block_count; k++) {
    each_alive(w, k, is_now);
    for (uint32_t i = r->blocks[k].first; i < r->blocks[k].end; i++) {
      MachineStep *p = work->steps + i;
      if (p->kind == K_NOTHING) {
        continue;
      }
      rename_read(w, &p->x);
      rename_read(w, &p->y);
      rename_read(w, &p->base);
      rename_read(w, &p->index);
      if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE || p->kind == K_RETURN) {
        for (uint32_t n = 0; n < work->groups[p->other].count; n++) {
          rename_read(w, &work->moves[work->groups[p->other].first + n].value);
        }
      }
      uint32_t *v;
      for (uint32_t n = 0; (v = written(w, p, n)); n++) {
        if (IS_VALUE(*v) && w->many[*v]) {
          uint32_t node = w->nodes++;
          w->now[*v] = node;
          *v = w->name[part_of(w, node)] - 1;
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
  uint32_t values = r->count;
  Webs w = {.r = r, .many = NEW(r->m, char, values + (size_t)1)};
  size_t most = 2 * find_many(&w); /* writes of them */
  if (!most) {
    return 0;
  }
  w.followed = NEW(r->m, uint64_t, r->words_alive + (size_t)1);
  for (uint32_t v = 0; v < values; v++) {
    if (w.many[v] && r->dense[v]) {
      set_bit(w.followed, r->dense[v] - 1);
    }
  }
  w.base = NEW(r->m, uint32_t, r->block_count + (size_t)1);
  for (size_t n = 0; n < (size_t)r->block_count * r->words_alive; n++) {
    for (uint64_t bits = r->alive[n] & w.followed[n % r->words_alive]; bits;
         bits &= bits - 1) {
      most++;
    }
  }
  w.value_of = RAW(r->m, uint32_t, most + 1);
  w.above = RAW(r->m, uint32_t, most + 1);
  w.now = NEW(r->m, uint32_t, values + (size_t)1);
  for (uint32_t k = 0; k < r->block_count; k++) {
    w.base[k] = w.nodes;
    for (uint32_t n = 0; n < r->words_alive; n++) {
      for (uint64_t bits = r->alive[(size_t)k * r->words_alive + n] & w.followed[n];
           bits; bits &= bits - 1) {
        new_node(&w, r->value_of[64 * n + lowest_bit(bits)]);
      }
    }
  }
  uint32_t first_write = w.nodes;
  find_parts(&w);
  w.name = NEW(r->m, uint32_t, w.nodes + (size_t)1);
  if (name_parts(&w)) {
    w.nodes = first_write;
    rename_parts(&w);
  }
  return r->w->f->register_count != values;
}
