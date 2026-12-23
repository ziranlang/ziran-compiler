#ifndef ZIRAN_NATIVE_FAST_SPARES_H
#define ZIRAN_NATIVE_FAST_SPARES_H

/* Records and arrays that a loop makes over and over.
 *
 * When nothing can reach the one that an operation made a turn or two ago, the loop
 * gives that one its new values instead of making another. Only registers may ever
 * have held it: what goes into a field, an array, a variable that others see or a
 * function that keeps it is made anew each time. A leaf whose answer is always a
 * record of its own takes the one to use again from its caller. */

enum {
  FATE_ANSWERED = 1, /* The result may be the operand itself. */
  FATE_KEPT = 2,     /* Something else may hold it from then on. */
  LEAF_PARAMETERS = 16,
  LEAF_SITES = 15 /* Positions of a leaf that make something, as far as it matters. */
};

#define LEAF_OTHER (UINT32_C(1) << 31)

/* What becomes of operand K of the operation at PC. */
static unsigned fast_fate(FastLoop *l, uint32_t pc, uint32_t k) {
  const ZxInstruction *op = l->f->code + pc;
  uint32_t ids[FAST_TARGETS];
  unsigned fate = 0;
  switch (op->op) {
  case ZX_OP_MOVE:
    return FATE_ANSWERED;
  case ZX_OP_TYPED_SELECT:
    return k > 1 ? FATE_ANSWERED : 0;
  case ZX_OP_GET:
    return k == 1 ? 0 : FATE_KEPT;
  case ZX_OP_SET:
    return k ? FATE_KEPT : 0;
  case ZX_OP_ARITH:
  case ZX_OP_UNARY:
  case ZX_OP_BRANCH:
  case ZX_OP_TYPED_UNBOX:
    return 0;
  case ZX_OP_METHOD:
  case ZX_OP_CALL:
  case ZX_OP_DIRECT: {
    if (fast_list_method(l, pc)) {
      return k == 1 ? 0 : FATE_KEPT;
    }
    if (op->op == ZX_OP_CALL && k == 1) {
      return FATE_KEPT;
    }
    uint32_t n = op->op == ZX_OP_METHOD && k == 1 ? 0 : k - 2;
    for (uint32_t i = fast_callees(l, pc, ids); i--;) {
      const FastLeaf *leaf = leaf_state(l->e->calls, ids[i]);
      if (n < l->e->calls->program->functions[ids[i]].arity) {
        fate |= leaf->gives >> n & 1 ? FATE_ANSWERED : 0;
        fate |= leaf->keeps >> n & 1 ? FATE_KEPT : 0;
      }
    }
    return fate;
  }
  }
  return FATE_KEPT;
}

/* The one position of the program that makes each value which PC gives, plus one, or
 * 0 if there is none. */
static uint64_t fast_source_of(FastLoop *l, uint32_t pc) {
  const ZxInstruction *op = l->f->code + pc;
  uint64_t own = ((uint64_t)l->e->id << 32 | pc) + 1, found = 0;
  uint32_t ids[FAST_TARGETS];
  if (l->makes && l->makes[pc]) {
    return op->op == ZX_OP_CALL && l->made[pc] == pc ? own : 0;
  }
  if (op->op == ZX_OP_OBJECT || op->op == ZX_OP_ARRAY) {
    return own;
  }
  if (!fast_calls(op) || fast_list_method(l, pc)) {
    return 0;
  }
  uint32_t count = fast_callees(l, pc, ids);
  for (uint32_t i = 0; i < count; i++) {
    uint64_t maker = leaf_state(l->e->calls, ids[i])->maker;
    if (!maker || (i && maker != found)) {
      return 0;
    }
    found = maker;
  }
  return found;
}

/* Learn what a leaf does with its parameters, and whether it always answers what one
 * position in it made, which nothing else holds. COUNT is the number of webs. */
static void leaf_facts(FastLoop *l, uint32_t count, FastLeaf *leaf) {
  uint32_t *holds = calloc(count, sizeof *holds);
  uint32_t sites[LEAF_SITES], site_count = 0, kept = 0, given = 0;
  _Static_assert(FAST_TARGETS * 4 <= LEAF_PARAMETERS, "a bit for each parameter");
  if (!holds) {
    zx_error("out of memory");
  }
  for (uint32_t r = 0; r < l->registers; r++) {
    const ZxInstruction *op =
        r < l->f->registers ? NULL : l->sources[r - l->f->registers];
    holds[fast_web(l, r + 1) - l->webs] |=
        op && op->op == ZX_OP_ARGUMENT ? UINT32_C(1) << op->args[1] : LEAF_OTHER;
  }
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t pc = 0; pc < l->end; pc++) {
      const ZxInstruction *op = l->f->code + pc;
      if (!fast_inside(l, pc) || !op->count) {
        continue;
      }
      int part = l->makes[pc] != MAKES_NOTHING;
      uint64_t source = fast_source_of(l, pc);
      uint32_t bits = 0;
      if (source) {
        uint32_t n = 0;
        while (n < site_count && sites[n] != pc) {
          n++;
        }
        if (n == site_count && n < LEAF_SITES) {
          sites[site_count++] = pc;
        }
        bits = n < LEAF_SITES ? UINT32_C(1) << (LEAF_PARAMETERS + n) : LEAF_OTHER;
      } else if (fast_source(l, op)) {
        bits = holds[fast_at(l, pc, 1) - l->webs];
      } else if (op->op != ZX_OP_MOVE && op->op != ZX_OP_TYPED_SELECT) {
        bits = LEAF_OTHER;
      }
      for (uint32_t k = 0; k < op->count; k++) {
        if (!(copy_operand(op, k) & OPERAND_READS) ||
            (part && (op->op != ZX_OP_SET || k != 2))) {
          continue;
        }
        uint32_t held = holds[fast_at(l, pc, k) - l->webs];
        if (op->op == ZX_OP_RETURN) {
          given |= held;
          continue;
        }
        unsigned fate = fast_fate(l, pc, k);
        bits |= fate & FATE_ANSWERED ? held : 0;
        kept |= fate & FATE_KEPT ? held : 0;
      }
      if (fast_defines(op)) {
        uint32_t *to = holds + (fast_at(l, pc, 0) - l->webs);
        again |= (bits & ~*to) != 0;
        *to |= bits;
      }
    }
  }
  free(holds);
  leaf->keeps = (uint16_t)kept;
  leaf->gives = (uint16_t)given;
  for (uint32_t n = 0; n < site_count; n++) {
    if (given == UINT32_C(1) << (LEAF_PARAMETERS + n) && !(given & kept)) {
      leaf->fresh = sites[n] + 1;
      leaf->maker = fast_source_of(l, sites[n]);
    }
  }
}

/* How many of the values that SITE makes the loop needs to keep apart, or 0 if it
 * can't tell when they are done with. By register, NOW and STATES say whether it can
 * hold the newest one (1) or one before that (2). */
static unsigned fast_ring_at(FastLoop *l, uint32_t site, unsigned char *states,
                             unsigned char *now) {
  uint32_t registers = l->f->registers, next[2];
  const CopyFlow *flow = l->flow;
  unsigned ring = 1;
  memset(states, 0, (size_t)flow->count * registers);
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t pc = l->head; pc < l->end; pc = fast_block_end(l, pc)) {
      if (!fast_inside(l, pc)) {
        continue;
      }
      uint32_t end = fast_block_end(l, pc);
      memcpy(now, states + (size_t)flow->block[pc] * registers, registers);
      for (uint32_t i = pc; i < end; i++) {
        const ZxInstruction *op = l->f->code + i;
        unsigned char result = 0;
        for (uint32_t k = 0; k < op->count; k++) {
          if (copy_operand(op, k) & OPERAND_READS && now[op->args[k]]) {
            unsigned fate = fast_fate(l, i, k);
            if (fate & FATE_KEPT) {
              return 0;
            }
            result |= fate & FATE_ANSWERED ? now[op->args[k]] : 0;
          }
        }
        if (i == site) {
          const uint64_t *live = l->live + (size_t)(i - l->head) * flow->width;
          for (uint32_t r = 0; r < registers; r++) {
            if (now[r] && copy_live(live, r)) {
              if (now[r] & 2) {
                return 0;
              }
              ring = 2;
            }
            now[r] = now[r] ? 2 : 0;
          }
          result = 1;
        }
        if (fast_defines(op)) {
          now[op->args[0]] = result;
        }
      }
      for (uint32_t n = fast_targets(l->f, end, next); n--;) {
        if (!fast_inside(l, next[n])) {
          continue;
        }
        unsigned char *to = states + (size_t)flow->block[next[n]] * registers;
        for (uint32_t r = 0; r < registers; r++) {
          again |= (now[r] & ~to[r]) != 0;
          to[r] |= now[r];
        }
      }
    }
  }
  return ring;
}

/* Find what the loop makes over and over. */
static void fast_spares(FastLoop *l) {
  unsigned char *states = malloc((size_t)(l->flow->count + 1) * l->f->registers);
  if (!states) {
    zx_error("out of memory");
  }
  for (uint32_t pc = l->head; pc < l->end && l->spare_count < FAST_SOURCES; pc++) {
    unsigned ring =
        fast_inside(l, pc) && fast_source_of(l, pc)
            ? fast_ring_at(l, pc, states,
                           states + (size_t)l->flow->count * l->f->registers)
            : 0;
    if (ring) {
      l->spares[l->spare_count] = pc;
      l->rings[l->spare_count++] = (unsigned char)ring;
    }
  }
  free(states);
}

/* How many spare values the loop has for what PC makes. */
static unsigned fast_ring(const FastLoop *l, uint32_t pc) {
  for (uint32_t n = 0; n < l->spare_count; n++) {
    if (l->spares[n] == pc) {
      return l->rings[n];
    }
  }
  return 0;
}

/* The value that PC can use again: null at first, and no text if there never is one. */
static FastText fast_spare(FastLoop *l, uint32_t pc) {
  if (l->leaf) {
    return fast_text_of("%s", l->fresh == pc + 1 ? "%reuse" : "");
  }
  return fast_ring(l, pc) ? fast_emit(l, "load ptr, ptr %%spare%u.0", pc)
                          : fast_text_of("%s", "");
}

/* Remember what PC has made for its next turn, or the one after that. */
static void fast_spared(FastLoop *l, uint32_t pc) {
  unsigned ring = l->leaf ? 0 : fast_ring(l, pc);
  if (!ring) {
    return;
  }
  FastPair v = fast_value(l, fast_at(l, pc, 0));
  FastText made = fast_emit(l, "inttoptr i64 %s to ptr", v.payload.s);
  if (ring == 2) {
    FastText last = fast_emit(l, "load ptr, ptr %%spare%u.1", pc);
    fprintf(l->out, "  store ptr %s, ptr %%spare%u.0\n", last.s, pc);
  }
  fprintf(l->out, "  store ptr %s, ptr %%spare%u.%u\n", made.s, pc, ring - 1);
}

#ifdef ZIRAN_SPOIL
/* For tests: what could still reach the SIZE values of SPARE finds nonsense there. */
static void fast_spoil(FastLoop *l, FastText spare, uint32_t size) {
  FastText at = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 7", spare.s);
  FastText items = fast_emit(l, "load ptr, ptr %s, !tbaa !10", at.s);
  for (uint32_t i = 0; i < size; i++) {
    FastText tag = fast_emit(l, "getelementptr %%Value, ptr %s, i64 %u", items.s, i);
    FastText bits = fast_emit(l, "getelementptr %%Value, ptr %s, i64 0, i32 1", tag.s);
    fprintf(l->out,
            "  store i32 77, ptr %s, !tbaa !14\n"
            "  store i64 6148914691236517205, ptr %s, !tbaa !14\n",
            tag.s, bits.s);
  }
}
#endif

/* An object of KIND with room for SIZE values for what PC makes, or the spare one, if
 * the runner has no wish to collect first. A spare record still has its class and its
 * names, because nothing in a loop can add or take one, but an array can have grown. */
static FastText fast_make(FastLoop *l, uint32_t pc, unsigned type, uint32_t kind,
                          uint32_t size, FastText names) {
  FastText spare = fast_spare(l, pc);
  uint32_t n = l->names++;
  if (spare.s[0]) {
    fprintf(l->out,
            "  store ptr %s, ptr %%making%u\n  %%have%u = icmp ne ptr %s, null\n"
            "  br i1 %%have%u, label %%again%u, label %%first%u, !prof !8\nfirst%u:\n",
            spare.s, pc, n, spare.s, n, n, n, n);
  }
  FastText made =
      fast_emit(l, "call ptr @zx_fast_%s(ptr %%ctx, i32 %u, ptr %s, i32 0, i32 %u)",
                type == ZX_ARRAY ? "list" : "record", ZX_SHAPE(kind, size), names.s,
                (l->e->id + pc) % ZX_SHAPES);
  fast_check(l, fast_emit(l, "icmp ne ptr %s, null", made.s));
  if (!spare.s[0]) {
    return made;
  }
  fprintf(l->out, "  store ptr %s, ptr %%making%u\n  br label %%made%u.0\nagain%u:\n",
          made.s, pc, n, n);
  if (type == ZX_ARRAY) {
    FastText at = fast_emit(l, "getelementptr %%Heap, ptr %s, i32 0, i32 4", spare.s);
    FastText count = fast_emit(l, "inttoptr i64 %u to ptr", size);
    fprintf(l->out, "  store ptr %s, ptr %s, !tbaa !10\n", count.s, at.s);
  }
#ifdef ZIRAN_SPOIL
  fast_spoil(l, spare, size);
  fprintf(l->out, "  br label %%first%u\nmade%u.0:\n", n, n);
#else
  fprintf(l->out, "  br label %%made%u.0\nmade%u.0:\n", n, n);
#endif
  return fast_emit(l, "load ptr, ptr %%making%u", pc);
}
#endif
