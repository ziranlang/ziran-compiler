/* The blocks of a function. See plan.h. */
#include "plan.h"

struct MachinePage {
  MachinePage *next;
  size_t size;
};

void *machine_raw(MachineMemory *m, size_t count, size_t size) {
  if (size && count > SIZE_MAX / 2 / size) {
    zx_error("out of memory");
  }
  size_t bytes = (count * size + 15) & ~(size_t)15;
  if (!m->pages || m->pages->size - m->used < bytes) {
    size_t room = m->pages ? 2 * m->pages->size : (size_t)1 << 16;
    while (room < bytes) {
      room *= 2;
    }
    MachinePage *page = malloc(sizeof *page + 16 + room);
    if (!page) {
      zx_error("out of memory");
    }
    *page = (MachinePage){m->pages, room};
    m->pages = page;
    m->used = 0;
  }
  char *start = (char *)m->pages + ((sizeof(MachinePage) + 15) & ~(size_t)15);
  void *made = start + m->used;
  m->used += bytes;
  return made;
}

void *machine_new(MachineMemory *m, size_t count, size_t size) {
  return memset(machine_raw(m, count, size), 0, count * size);
}

void *machine_longer(MachineMemory *m, void *list, size_t count, size_t *capacity,
                     size_t size) {
  if (count < *capacity) {
    return list;
  }
  *capacity = *capacity ? 2 * *capacity : 64;
  void *made = machine_raw(m, *capacity, size);
  return count ? memcpy(made, list, count * size) : made;
}

void machine_back(MachineMemory *m, MachineMemory mark) {
  /* A page that got full in between stays full. */
  if (m->pages == mark.pages) {
    m->used = mark.used;
  }
}

void machine_reset(MachineMemory *m) {
  while (m->pages && m->pages->next) {
    MachinePage *old = m->pages->next;
    m->pages->next = old->next;
    free(old);
  }
  m->used = 0;
}

void machine_release(MachineMemory *m) {
  while (m->pages) {
    MachinePage *next = m->pages->next;
    free(m->pages);
    m->pages = next;
  }
  m->used = 0;
}

int machine_ends(const MachineFunction *f, const MachineOp *op) {
  switch (op->op) {
  case MO_JUMP:
  case MO_BRANCH:
  case MO_SWITCH:
  case MO_RETURN:
  case MO_UNREACHABLE:
  case MO_TRAP:
  case MO_SWITCH_STACK:
    return 1;
  case MO_CALL:
  case MO_CALL_VALUE:
    return f->calls[op->b].never;
  default:
    return 0;
  }
}

/* The labels that the last operation of a block goes to. TARGETS has room for all. */
static uint32_t targets_of(const MachineFunction *f, const MachineOp *op,
                           uint32_t *targets) {
  switch (op->op) {
  case MO_JUMP:
    targets[0] = op->a;
    return 1;
  case MO_BRANCH:
    targets[0] = op->b;
    targets[1] = op->c;
    return 2;
  case MO_SWITCH: {
    const MachineSwitch *s = f->switches + op->b;
    for (uint32_t k = 0; k < s->count; k++) {
      targets[k] = f->cases[s->first + k].label;
    }
    targets[s->count] = s->other;
    return s->count + 1;
  }
  default:
    return 0;
  }
}

typedef struct {
  uint32_t block, edge;
} Visit;

/* Numbers the blocks that are reached in reverse postorder. Returns how many. */
static uint32_t order_blocks(MachineMemory *m, MachineFlow *flow, uint32_t *sorted) {
  Visit *stack = NEW(m, Visit, flow->count + (size_t)1);
  unsigned char *seen = NEW(m, unsigned char, flow->count + (size_t)1);
  uint32_t depth = 0, last = flow->count;
  if (flow->count) {
    stack[depth++] = (Visit){0, 0};
    seen[0] = 1;
  }
  while (depth) {
    Visit *top = stack + depth - 1;
    const MachineBlock *b = flow->blocks + top->block;
    if (top->edge < b->next_count) {
      uint32_t to = flow->edges[b->next + top->edge++];
      if (!seen[to]) {
        seen[to] = 1;
        stack[depth++] = (Visit){to, 0};
      }
    } else {
      sorted[--last] = top->block;
      depth--;
    }
  }
  uint32_t reached = flow->count - last;
  memmove(sorted, sorted + last, reached * sizeof *sorted);
  for (uint32_t k = 0; k < reached; k++) {
    flow->blocks[sorted[k]].order = k + 1;
  }
  return reached;
}

/* Cooper, Harvey and Kennedy, A Simple, Fast Dominance Algorithm. */
static void find_dominators(MachineMemory *m, MachineFlow *flow, const uint32_t *sorted,
                            uint32_t reached) {
  MachineBlock *blocks = flow->blocks;
  for (uint32_t k = 0; k < reached; k++) {
    blocks[sorted[k]].dominator = V_NONE;
  }
  if (reached) {
    blocks[sorted[0]].dominator = sorted[0];
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = 1; k < reached; k++) {
      MachineBlock *b = blocks + sorted[k];
      uint32_t found = V_NONE;
      for (uint32_t e = 0; e < b->before_count; e++) {
        uint32_t other = flow->edges[b->before + e];
        if (!blocks[other].order || blocks[other].dominator == V_NONE) {
          continue;
        }
        if (found == V_NONE) {
          found = other;
          continue;
        }
        while (found != other) {
          while (blocks[found].order > blocks[other].order) {
            found = blocks[found].dominator;
          }
          while (blocks[other].order > blocks[found].order) {
            other = blocks[other].dominator;
          }
        }
      }
      if (b->dominator != found) {
        b->dominator = found;
        changed = 1;
      }
    }
  }
  /* The size of each tree, then the place of each block in a walk over the trees. */
  uint32_t *size = NEW(m, uint32_t, flow->count + (size_t)1);
  uint32_t *used = NEW(m, uint32_t, flow->count + (size_t)1);
  for (uint32_t k = reached; k-- > 0;) {
    size[sorted[k]]++;
    if (k) {
      size[blocks[sorted[k]].dominator] += size[sorted[k]];
    }
  }
  for (uint32_t k = 0; k < reached; k++) {
    MachineBlock *b = blocks + sorted[k];
    if (k) {
      b->enter = blocks[b->dominator].enter + 1 + used[b->dominator];
      used[b->dominator] += size[sorted[k]];
    }
    b->leave = b->enter + size[sorted[k]] - 1;
  }
}

void machine_flow(MachineMemory *m, const MachineFunction *f, MachineFlow *flow) {
  uint32_t count = (uint32_t)f->count, most = 0;
  unsigned char *starts = NEW(m, unsigned char, count + (size_t)1);
  if (count) {
    starts[0] = 1;
  }
  size_t edges = 0;
  for (uint32_t i = 0; i < count; i++) {
    if (machine_ends(f, f->code + i) && i + 1 < count) {
      starts[i + 1] = 1;
    }
    if (f->code[i].op == MO_SWITCH) {
      uint32_t cases = f->switches[f->code[i].b].count + 1;
      edges += cases;
      most = most > cases ? most : cases;
    }
  }
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] < count) {
      starts[f->labels[k]] = 1;
    }
  }
  uint32_t blocks = 0;
  uint32_t *block_at = NEW(m, uint32_t, count + (size_t)1);
  for (uint32_t i = 0; i < count; i++) {
    blocks += starts[i];
    block_at[i] = blocks - 1;
  }
  flow->count = blocks;
  flow->blocks = NEW(m, MachineBlock, blocks + (size_t)1);
  flow->label_block = NEW(m, uint32_t, f->label_count + 1);
  flow->edges = NEW(m, uint32_t, 2 * (edges + 2 * (size_t)blocks));
  for (size_t k = 0; k < f->label_count; k++) {
    flow->label_block[k] = f->labels[k] < count ? block_at[f->labels[k]] : V_NONE;
  }
  uint32_t *targets = NEW(m, uint32_t, most + (size_t)2), used = 0;
  for (uint32_t i = 0, k = 0; i < count; i++) {
    if (!starts[i]) {
      continue;
    }
    MachineBlock *b = flow->blocks + k;
    b->first = i;
    b->end = i + 1;
    while (b->end < count && !starts[b->end]) {
      b->end++;
    }
    const MachineOp *last = f->code + b->end - 1;
    b->next = used;
    if (!machine_ends(f, last)) {
      flow->edges[used++] = k + 1;
    } else {
      uint32_t n = targets_of(f, last, targets);
      for (uint32_t e = 0; e < n; e++) {
        flow->edges[used++] = flow->label_block[targets[e]];
      }
    }
    b->next_count = used - b->next;
    k++;
  }
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; e < flow->blocks[k].next_count; e++) {
      flow->blocks[flow->edges[flow->blocks[k].next + e]].before_count++;
    }
  }
  for (uint32_t k = 0; k < blocks; k++) {
    flow->blocks[k].before = used;
    used += flow->blocks[k].before_count;
    flow->blocks[k].before_count = 0;
  }
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; e < flow->blocks[k].next_count; e++) {
      MachineBlock *to = flow->blocks + flow->edges[flow->blocks[k].next + e];
      flow->edges[to->before + to->before_count++] = k;
    }
  }
  uint32_t *sorted = NEW(m, uint32_t, blocks + (size_t)1);
  uint32_t reached = order_blocks(m, flow, sorted);
  find_dominators(m, flow, sorted, reached);
  /* A jump back makes a loop of what is between, which is close enough. */
  int32_t *change = NEW(m, int32_t, blocks + (size_t)2);
  for (uint32_t k = 0; k < blocks; k++) {
    if (!flow->blocks[k].order) {
      continue;
    }
    uint32_t back = V_NONE;
    for (uint32_t e = 0; e < flow->blocks[k].next_count; e++) {
      uint32_t to = flow->edges[flow->blocks[k].next + e];
      back = to <= k && to < back ? to : back;
    }
    if (back != V_NONE) {
      change[back]++;
      change[k + 1]--;
    }
  }
  int32_t depth = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    depth += change[k];
    flow->blocks[k].depth = (uint32_t)depth;
  }
}

void machine_reads(MachineFunction *f, MachineOp *op, MachineVisit *visit, void *data) {
  int a = 0, b = 0, c = 0;
  switch (op->op) {
  case MO_COPY:
  case MO_NEG:
  case MO_NOT:
  case MO_CONVERT:
  case MO_SQRT:
  case MO_ABS:
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
  case MO_BSWAP:
  case MO_LOAD:
  case MO_FILL:
  case MO_BRANCH:
  case MO_SWITCH:
  case MO_CALL_VALUE:
  case MO_RETURN:
  case MO_VA_START:
  case MO_SAVED_REGISTERS:
    a = 1;
    break;
  case MO_SELECT:
  case MO_ATOMIC:
  case MO_VECTOR:
    a = b = c = 1;
    break;
  case MO_NOTHING:
  case MO_CONST:
  case MO_SYMBOL:
  case MO_STACK:
  case MO_FENCE:
  case MO_PAUSE:
  case MO_FRAME_ADDRESS:
  case MO_JUMP:
  case MO_CALL:
  case MO_UNREACHABLE:
  case MO_TRAP:
    break;
  default:
    a = b = 1;
    break;
  }
  if (a && op->a != MACHINE_NONE) {
    visit(data, &op->a);
  }
  if (b && op->b != MACHINE_NONE) {
    visit(data, &op->b);
  }
  if (c && op->c != MACHINE_NONE) {
    visit(data, &op->c);
  }
  if (op->op == MO_CALL || op->op == MO_CALL_VALUE) {
    MachineCall *call = f->calls + op->b;
    for (uint32_t k = 0; k < call->count; k++) {
      visit(data, &f->arguments[call->arguments + k].reg);
    }
    if (!call->result.type && call->result.size) {
      visit(data, &call->result.reg);
    }
  }
}
