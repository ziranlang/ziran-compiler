/* Saved frames are indexed by the original library function, before either
 * linker removes unreachable functions. Only the body is reused. The image
 * header, signature, name and module always come from the current graph. */
CPartCode compiler_c_part;

typedef struct {
  Graph frames, references;
  uint32_t hits;
} PartFrames;

static void part_frames_begin(PartFrames *cache, CPartCode *part) {
  if (part->reading) {
    if (part->code.length % 4 || part->code.length / 4 < part->count) {
      zx_error("invalid C part code table");
    }
    cache->frames.words = (uint32_t *)part->code.data;
    cache->frames.size = part->code.length / 4;
  } else {
    memset(reserve(&cache->frames, part->count), 0, part->count * sizeof(uint32_t));
  }
}

/* Untrimmed instructions are those of the checked prelink record. Relocation
 * can still change a call target, a string index or a module number. Keep
 * linker-dependent imports and cross-unit calls in the current link, and
 * check every local callee's original identity and new index before reuse. */
static uint32_t part_references(PartFrames *cache, CPartCode *part, Linkage *link,
                                uint32_t i) {
  if (i >= part->linked || !part->original[i]) {
    return 0;
  }
  const ZxFunction *fn = link->program->functions + i;
  if (link->bindings[fn->module]) {
    return 0;
  }
  Graph *refs = &cache->references;
  refs->size = 0;
  push(refs, fn->module);
  push(refs, fn->length);
  for (uint32_t j = 0; j < fn->length; j++) {
    const ZxInstruction *op = fn->code + j;
    switch (op->op) {
    case ZX_OP_GLOBAL_GET:
    case ZX_OP_GLOBAL_SET:
      if (op->args[op->op == ZX_OP_GLOBAL_GET] != fn->module) {
        return 0;
      }
      break;
    case ZX_OP_STRING:
    case ZX_OP_OBJECT:
    case ZX_OP_METHOD:
    case ZX_OP_METHOD_SPREAD:
    case ZX_OP_NATIVE:
    case ZX_OP_SERVICE:
    case ZX_OP_VALUE_SERVICE:
      return 0;
    default: {
      const uint32_t *ref = zx_function_operand(op->op, op->args, op->count);
      if (ref) {
        if (*ref >= part->linked || !part->original[*ref]) {
          return 0;
        }
        push(refs, *ref);
        push(refs, part->original[*ref]);
      }
    }
    }
  }
  return part->original[i];
}

static int part_restore_frame(PartFrames *cache, uint32_t id, Graph *g,
                              LineTable *lines) {
  const Graph *saved = &cache->frames, *refs = &cache->references;
  uint32_t pos = saved->words[id - 1];
  if (!pos) {
    return 0;
  }
  if (pos > saved->size || saved->size - pos < 5) {
    zx_error("invalid C part frame");
  }
  const uint32_t *record = saved->words + pos;
  uint32_t n = record[0], words = record[1], bytes = record[2];
  if ((uint64_t)n + words + ((uint64_t)bytes + 3) / 4 > saved->size - pos - 5) {
    zx_error("short C part frame");
  }
  if (n != refs->size || lines->line != record[3] ||
      memcmp(record + 5, refs->words, n * sizeof(uint32_t))) {
    return 0;
  }
  const uint32_t *body = record + 5 + n;
  g->words[g->size - 5] = (words + 4) * 4;
  memcpy(reserve(g, words), body, words * sizeof(uint32_t));
  memcpy(line_bytes(&lines->bytes, lines->length, bytes), body + words, bytes);
  lines->length += bytes;
  lines->line = record[4];
  lines->used |= bytes > 1;
  cache->hits++;
  return 1;
}

static void part_save_frame(PartFrames *cache, uint32_t id, Graph *g, size_t start,
                            LineTable *lines, size_t before, uint32_t line) {
  Graph *saved = &cache->frames, *refs = &cache->references;
  size_t words = g->size - start, bytes = lines->length - before;
  saved->words[id - 1] = saved->size;
  push(saved, refs->size);
  push(saved, words);
  push(saved, bytes);
  push(saved, line);
  push(saved, lines->line);
  memcpy(reserve(saved, refs->size), refs->words, refs->size * sizeof(uint32_t));
  memcpy(reserve(saved, words), g->words + start, words * sizeof(uint32_t));
  uint32_t *dest = reserve(saved, (bytes + 3) / 4);
  dest[(bytes - 1) / 4] = 0;
  memcpy(dest, (unsigned char *)lines->bytes.words + before, bytes);
}
