/* Compiles the units of a program. See machine.h and plan.h. */
#include "machine.h"
#include "inline.h"
#include "objects.h"
#include "plan.h"
#include <pthread.h>

/* ---------- symbols ---------- */

int machine_is_direct(const MachineUnit *u, uint32_t symbol) {
  const MachineSymbol *s = u->symbols + symbol;
  return !s->is_thread_local && (s->place != MD_UNDEFINED || s->is_near) &&
         !(s->binding == MB_WEAK && s->place == MD_UNDEFINED);
}

uint32_t machine_library(MachineUnit *u, const char *name) {
  for (size_t k = u->symbol_count; k-- > 0;) {
    if (u->symbols[k].name && u->symbols[k].binding != MB_LOCAL &&
        !strcmp(u->symbols[k].name, name)) {
      return (uint32_t)k;
    }
  }
  return machine_symbol(
      u, (MachineSymbol){.name = name, .binding = MB_GLOBAL, .is_function = 1});
}

static size_t hash_name(const char *name) {
  size_t hash = 5381;
  while (*name) {
    hash = 33 * hash ^ (unsigned char)*name++;
  }
  return hash;
}

/* Marks what a unit uses and another one defines. */
static void join_units(MachineUnit **units, size_t count) {
  size_t names = 0, size = 64;
  for (size_t n = 0; n < count; n++) {
    names += units[n]->symbol_count;
  }
  while (size < 2 * names) {
    size *= 2;
  }
  const char **table = calloc(size, sizeof *table);
  if (!table) {
    zx_error("out of memory");
  }
  for (int pass = 0; pass < 2; pass++) {
    for (size_t n = 0; n < count; n++) {
      for (size_t k = 0; k < units[n]->symbol_count; k++) {
        MachineSymbol *s = units[n]->symbols + k;
        if (!s->name || s->binding == MB_LOCAL || (s->place == MD_UNDEFINED) != pass) {
          continue;
        }
        size_t at = hash_name(s->name) & (size - 1);
        while (table[at] && strcmp(table[at], s->name)) {
          at = (at + 1) & (size - 1);
        }
        if (pass) {
          s->is_near = table[at] != NULL;
        } else {
          table[at] = s->name;
        }
      }
    }
  }
  free(table);
}

/* ---------- units ---------- */

static void plan_function(MachineMemory *memory, MachineUnit *u, uint32_t which,
                          const MachineOptions *options, MachineItems *items) {
  MachineFunction *f = u->functions[which];
  machine_reset(memory);
  MachineWork w = {.memory = memory, .unit = u, .f = f, .level = options->level};
  machine_parameters(&w);
  if (options->level) {
    if (options->level > 1) {
      machine_loops(memory, u, f);
    }
    machine_jumps(memory, f);
    machine_fold(memory, u, f);
  }
  machine_select(&w);
  machine_registers(&w);
  items->function_item[which] = (uint32_t)items->count;
  machine_items(&w, items);
}

static void compile_unit(MachineUnit *u, const MachineOptions *options,
                         ziran_elf_object *object) {
  MachineMemory memory = {0};
  MachineItems items = {0};
  MachineCode code;
  machine_inline(u, options->level);
  if (options->level) {
    machine_objects(u);
  }
  items.function_item = calloc(u->function_count + 1, sizeof *items.function_item);
  if (!items.function_item) {
    zx_error("out of memory");
  }
  for (uint32_t k = 0; k < u->function_count; k++) {
    plan_function(&memory, u, k, options, &items);
  }
  machine_release(&memory);
  machine_finish_items(&items);
  machine_rules(&items, &code);
  machine_object_file(u, &items, &code, object);
  free(items.words);
  free(items.relocations);
  free(items.function_item);
  free(code.code);
  free(code.sizes);
  free(code.places);
}

typedef struct {
  MachineUnit **units;
  size_t count, next;
  const MachineOptions *options;
  ziran_elf_object *objects;
  pthread_mutex_t lock;
} Queue;

static void *work(void *data) {
  Queue *q = data;
  for (;;) {
    pthread_mutex_lock(&q->lock);
    size_t k = q->next++;
    pthread_mutex_unlock(&q->lock);
    if (k >= q->count) {
      return NULL;
    }
    compile_unit(q->units[k], q->options, q->objects + k);
  }
}

void machine_compile(MachineUnit **units, size_t count, const MachineOptions *options,
                     ziran_elf_object *objects) {
  enum { MOST_THREADS = 64 };

  Queue q = {.units = units, .count = count, .options = options, .objects = objects};
  pthread_t threads[MOST_THREADS];
  size_t wanted = options->threads < count ? options->threads : count, running = 0;
  join_units(units, count);
  pthread_mutex_init(&q.lock, NULL);
  while (running + 1 < wanted && running < MOST_THREADS &&
         !pthread_create(threads + running, NULL, work, &q)) {
    running++;
  }
  work(&q);
  while (running) {
    pthread_join(threads[--running], NULL);
  }
  pthread_mutex_destroy(&q.lock);
}
