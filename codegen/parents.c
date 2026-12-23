/* ZX01's Parents table as the compiler builds it. */
#include "parents.h"

#include <stdlib.h>
#include <string.h>

#include "../core/source.h"
#include "../../zx/builtin_ids.h"
#include "../../zx/opcodes.h"

/* A kind given out has an entry from then on, whose function comes later. */
uint32_t parents_new_kind(ZxProgram *p) {
  uint32_t kind = PARENTS_FIRST_CLASS;
  for (uint32_t i = 0; i < p->parent_count; i++) {
    if (p->parents[i].kind >= kind) {
      kind = p->parents[i].kind + 1;
    }
  }
  if (kind > INT16_MAX) {
    zx_error("too many classes for ZX01's table of parents");
  }
  parents_add(p, kind, UINT32_MAX, 0, NULL, 0);
  return kind;
}

static int by_number(const void *a, const void *b) {
  uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
  return (x > y) - (x < y);
}

/* Sorted and each once, as the image has them. */
static uint32_t sort_names(uint32_t *names, uint32_t count) {
  qsort(names, count, sizeof *names, by_number);
  uint32_t kept = 0;
  for (uint32_t i = 0; i < count; i++) {
    if (!kept || names[i] != names[kept - 1]) {
      names[kept++] = names[i];
    }
  }
  return kept;
}

void parents_add(ZxProgram *p, uint32_t kind, uint32_t initializer, uint32_t base,
                 const uint32_t *names, uint32_t count) {
  for (uint32_t i = 0; i < p->parent_count; i++) {
    ZxImageParent *known = &p->parents[i];
    if (known->kind != kind) {
      continue;
    }
    if (known->initializer != UINT32_MAX) {
      zx_error("a second parent for kind %u", (unsigned)kind);
    }
    uint32_t *copy = malloc((count ? count : 1) * sizeof *copy);
    if (!copy) {
      zx_error("out of memory");
    }
    if (count) {
      memcpy(copy, names, count * sizeof *copy);
    }
    free(known->names);
    *known = (ZxImageParent){.kind = kind,
                             .initializer = initializer,
                             .base = base,
                             .name_count = sort_names(copy, count),
                             .names = copy};
    return;
  }
  ZxImageParent *all = realloc(p->parents, (p->parent_count + 1) * sizeof *all);
  uint32_t *copy = malloc((count ? count : 1) * sizeof *copy);
  if (!all || !copy) {
    zx_error("out of memory");
  }
  if (count) {
    memcpy(copy, names, count * sizeof *copy);
  }
  /* Kept in order of kind: the reader wants each base before what uses it. */
  uint32_t at = p->parent_count;
  while (at && all[at - 1].kind > kind) {
    all[at] = all[at - 1];
    at--;
  }
  all[at] = (ZxImageParent){.kind = kind,
                            .initializer = initializer,
                            .base = base,
                            .name_count = sort_names(copy, count),
                            .names = copy};
  p->parents = all;
  p->parent_count++;
}

void parents_forget_values(ZxProgram *p) {
  uint32_t kept = 0;
  for (uint32_t i = 0; i < p->parent_count; i++) {
    ZxImageParent parent = p->parents[i];
    if (parent.kind < PARENTS_FIRST_CLASS) {
      free(parent.names);
      continue;
    }
    parent.base = parent.base < PARENTS_FIRST_CLASS ? 0 : parent.base;
    p->parents[kept++] = parent;
  }
  p->parent_count = kept;
}

int parents_initializer(const ZxProgram *p, uint32_t function) {
  for (uint32_t i = 0; i < p->parent_count; i++) {
    if (p->parents[i].initializer == function) {
      return 1;
    }
  }
  return 0;
}

void parents_texts(const ZxProgram *p, uint32_t *used) {
  for (uint32_t i = 0; i < p->parent_count; i++) {
    for (uint32_t j = 0; j < p->parents[i].name_count; j++) {
      used[p->parents[i].names[j]] = 1;
    }
  }
}

/* An entry whose function is gone belongs to a file that the image no longer holds,
 * such as a package's copy that its source replaced: the file's own code is gone with
 * it. */
void parents_relocate(ZxProgram *p, const uint32_t *functions, uint32_t function_count,
                      const uint32_t *texts) {
  uint32_t kept = 0;
  for (uint32_t i = 0; i < p->parent_count; i++) {
    ZxImageParent *parent = &p->parents[i];
    if (functions && parent->initializer != UINT32_MAX) {
      if (parent->initializer >= function_count ||
          functions[parent->initializer] == UINT32_MAX) {
        free(parent->names);
        continue;
      }
      parent->initializer = functions[parent->initializer];
    }
    if (texts) {
      for (uint32_t j = 0; j < parent->name_count; j++) {
        parent->names[j] = texts[parent->names[j]];
      }
      parent->name_count = sort_names(parent->names, parent->name_count);
    }
    p->parents[kept++] = *parent;
  }
  p->parent_count = kept;
}
