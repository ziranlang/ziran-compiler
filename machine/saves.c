/* Decides which pieces of a value go to the frame only before the calls that would
 * lose them, instead of at each write. That helps loops with calls in rare branches.
 *
 * It works for a value that nothing needs behind the loop of the piece, where every
 * way to such a call either has the value in the piece or saved it already. */
#include "split.h"

typedef struct {
  Split *s;
  uint32_t words;    /* of a set of pieces: a bit for each in MADE */
  uint32_t *first;   /* the pieces of each value, plus one */
  uint32_t *next;    /* and the next one of the same value, plus one */
  uint64_t *inside;  /* for each block: the pieces that stand for their value in it */
  uint64_t *alive;   /* those whose value is alive before it */
  uint64_t *lost;    /* those that may not hold their value before it, after a call */
  uint64_t *unsaved; /* those that may hold more than the frame before it */
  uint64_t *after;   /* for each call in STEPS: those that something needs after it */
  uint64_t *reloads; /* and those that are read again after it */
  uint64_t *early;   /* the ones that cannot be late */
  uint64_t *cost, *late_cost;
} Saves;

typedef struct {
  Saves *a;
  uint32_t block;
  uint64_t *set;    /* gets each piece that a step uses, */
  uint64_t *unset;  /* or loses it */
  uint64_t *weight; /* adds the weight of the block for each */
} Visit;

static void visit(void *data, uint32_t reg) {
  const Visit *v = data;
  const Split *s = v->a->s;
  uint32_t value = reg < s->count ? s->instead[reg] : reg;
  if (value >= s->count) {
    return;
  }
  for (uint32_t n = v->a->first[value]; n; n = v->a->next[n - 1]) {
    if (!has_bit(v->a->inside + (size_t)v->block * v->a->words, n - 1)) {
      continue;
    }
    if (v->set) {
      set_bit(v->set, n - 1);
    }
    if (v->unset) {
      v->unset[(n - 1) / 64] &= ~(UINT64_C(1) << (n - 1) % 64);
    }
    if (v->weight) {
      v->weight[n - 1] += s->r->blocks[v->block].weight;
    }
  }
}

static void find_inside(Saves *a) {
  const Split *s = a->s;
  const Registers *r = s->r;
  for (uint32_t n = 0; n < s->made_count; n++) {
    a->next[n] = a->first[s->made[n].value];
    a->first[s->made[n].value] = n + 1;
    for (uint32_t k = 0; k < r->block_count; k++) {
      if (has_bit(s->w->loops[s->made[n].loop].blocks, k)) {
        set_bit(a->inside + (size_t)k * a->words, n);
      }
    }
  }
  for (uint32_t k = 0; k < r->block_count; k++) {
    for (uint32_t word = 0; word < r->words_alive; word++) {
      for (uint64_t bits = r->alive[(size_t)k * r->words_alive + word]; bits;
           bits &= bits - 1) {
        uint32_t v = s->instead[r->value_of[64 * word + lowest_bit(bits)]];
        for (uint32_t n = a->first[v]; n; n = a->next[n - 1]) {
          set_bit(a->alive + (size_t)k * a->words, n - 1);
        }
      }
    }
  }
}

/* Goes back through block K for what is needed after each call. */
static void find_after(Saves *a, uint32_t k) {
  Split *s = a->s;
  const Block *b = s->r->blocks + k;
  uint64_t *now = NEW(s->m, uint64_t, a->words);
  for (uint32_t e = 0; e < b->next_count; e++) {
    uint32_t to = s->r->edges[b->next + e];
    for (uint32_t word = 0; word < a->words; word++) {
      uint64_t alive = a->alive[(size_t)to * a->words + word];
      uint64_t inside = a->inside[(size_t)k * a->words + word];
      now[word] |= alive;
      a->early[word] |= alive & inside & ~a->inside[(size_t)to * a->words + word];
    }
  }
  Visit reads = {.a = a, .block = k, .set = now};
  Visit writes = {.a = a, .block = k, .unset = now, .weight = a->cost};
  for (uint32_t at = s->first_step[k + 1]; at-- > s->first_step[k];) {
    const MachineStep *p = s->w->steps + s->steps[at];
    machine_step_writes(s->w, p, visit, &writes);
    if (machine_is_call(p)) {
      memcpy(a->after + (size_t)at * a->words, now, a->words * sizeof *now);
      Visit again = {.a = a, .block = k, .set = a->reloads + (size_t)at * a->words};
      for (uint32_t n = s->call_reload[s->steps[at]]; n; n = s->reloads[n - 1].here) {
        visit(&again, s->reloads[n - 1].value);
      }
    }
    machine_step_reads(s->w, p, visit, &reads);
  }
  /* What is read again behind an inner loop was lost in there at some call. */
  Visit exits = {.a = a, .block = k, .set = a->early};
  for (uint32_t n = s->exit_reload[k]; n; n = s->reloads[n - 1].here) {
    visit(&exits, s->reloads[n - 1].value);
  }
}

static void add_save(Saves *a, uint32_t at, uint32_t n, uint32_t weight) {
  Split *s = a->s;
  s->saves = machine_longer(s->m, s->saves, s->save_count, &s->save_capacity,
                            sizeof *s->saves);
  s->saves[s->save_count++] = (Save){.made = n, .here = s->call_save[s->steps[at]]};
  s->call_save[s->steps[at]] = (uint32_t)s->save_count;
  a->late_cost[n] += weight;
}

/* Goes through block K with the sets from before it. Notes the saves if NOTE is true.
 */
static void go_through(Saves *a, uint32_t k, uint64_t *lost, uint64_t *unsaved,
                       int note) {
  const Split *s = a->s;
  Visit written = {.a = a, .block = k, .set = unsaved, .unset = lost};
  for (uint32_t at = s->first_step[k]; at < s->first_step[k + 1]; at++) {
    const MachineStep *p = s->w->steps + s->steps[at];
    if (machine_is_call(p)) {
      const uint64_t *after = a->after + (size_t)at * a->words;
      const uint64_t *reloads = a->reloads + (size_t)at * a->words;
      for (uint32_t word = 0; word < a->words; word++) {
        uint64_t saves =
            after[word] & unsaved[word] & a->inside[(size_t)k * a->words + word];
        a->early[word] |= note ? saves & lost[word] : 0;
        for (uint64_t bits = note ? saves : 0; bits; bits &= bits - 1) {
          add_save(a, at, 64 * word + lowest_bit(bits), s->r->blocks[k].weight);
        }
        unsaved[word] = 0;
        lost[word] = ~reloads[word];
      }
    }
    machine_step_writes(s->w, p, visit, &written);
  }
}

void machine_find_saves(Split *s) {
  if (!s->made_count) {
    return;
  }
  const Registers *r = s->r;
  uint32_t blocks = r->block_count, words = (uint32_t)(s->made_count + 63) / 64;
  size_t sets = (size_t)blocks * words, steps = (size_t)s->first_step[blocks] * words;
  Saves a = {.s = s,
             .words = words,
             .first = NEW(s->m, uint32_t, s->count + (size_t)1),
             .next = NEW(s->m, uint32_t, s->made_count),
             .inside = NEW(s->m, uint64_t, sets),
             .alive = NEW(s->m, uint64_t, sets),
             .lost = NEW(s->m, uint64_t, sets),
             .unsaved = NEW(s->m, uint64_t, sets),
             .after = NEW(s->m, uint64_t, steps + 1),
             .reloads = NEW(s->m, uint64_t, steps + 1),
             .early = NEW(s->m, uint64_t, words),
             .cost = NEW(s->m, uint64_t, s->made_count),
             .late_cost = NEW(s->m, uint64_t, s->made_count)};
  uint64_t *lost = NEW(s->m, uint64_t, words), *unsaved = NEW(s->m, uint64_t, words);
  find_inside(&a);
  for (uint32_t k = 0; k < blocks; k++) {
    find_after(&a, k);
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = 0; k < blocks; k++) {
      memcpy(lost, a.lost + (size_t)k * words, words * sizeof *lost);
      memcpy(unsaved, a.unsaved + (size_t)k * words, words * sizeof *unsaved);
      go_through(&a, k, lost, unsaved, 0);
      for (uint32_t e = 0; e < r->blocks[k].next_count; e++) {
        size_t to = (size_t)r->edges[r->blocks[k].next + e] * words;
        for (uint32_t word = 0; word < words; word++) {
          /* A way into the loop fills the piece from the frame. */
          uint64_t both = a.inside[(size_t)k * words + word] & a.inside[to + word];
          uint64_t more = lost[word] & both & ~a.lost[to + word];
          uint64_t open = unsaved[word] & both & ~a.unsaved[to + word];
          a.lost[to + word] |= more;
          a.unsaved[to + word] |= open;
          changed |= (more | open) != 0;
        }
      }
    }
  }
  for (uint32_t k = 0; k < blocks; k++) {
    go_through(&a, k, a.lost + (size_t)k * words, a.unsaved + (size_t)k * words, 1);
  }
  for (uint32_t n = 0; n < s->made_count; n++) {
    s->made[n].late = !has_bit(a.early, n) && a.late_cost[n] < a.cost[n];
  }
}
