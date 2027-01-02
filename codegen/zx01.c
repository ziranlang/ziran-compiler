/* Link producers, verify and optimize typed bodies, then pack the ZX01 image. */
#include "encode.h"
#include "ir_builder.h"
#include "ir_optimize.h"
#include "ir_pack.h"
#include "../../zx/image.h"
#include "../../zx/ops01.h"
#include "../../zx/ssa.h"
#include "word_range.h"
#include "parents.h"
#include "../core/numeric.h"
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#include <stdlib.h>
#include <string.h>

/* Standalone graph consumers link the encoder without the CLI profiler. */
#ifdef ZIRAN_NATIVE
#include "../core/profile.h"
#define ENCODE_BEGIN(name)                                                             \
  CompilerProfile profile_##name;                                                      \
  compiler_profile_enter(&profile_##name, "encode." #name, NULL)
#define ENCODE_END(name) compiler_profile_leave(&profile_##name)
#else
#define ENCODE_BEGIN(name) ((void)0)
#define ENCODE_END(name) ((void)0)
#endif

#define NONE UINT32_MAX

typedef IrWords Graph;

static inline uint32_t *reserve(Graph *g, size_t count) {
  return ir_reserve(g, count);
}

static void push(Graph *g, uint32_t x) {
  if (g->size < g->capacity) {
    g->words[g->size++] = x;
  } else {
    *reserve(g, 1) = x;
  }
}

static uint32_t *slots(uint32_t n) {
  uint32_t *p = calloc(n ? n : 1, sizeof *p);
  if (!p) {
    zx_error("out of memory");
  }
  return p;
}

/* A linked C translation unit may need another unit's static storage or
 * function address. Access it through a direct call into its owner. */
typedef struct {
  const ZxProgram *program;
  uint32_t **accessors[2], **bindings, count[2], next;
  Graph operands, scratch, control, typed, words, types;
  uint32_t *signature_offsets, import_count;
} Linkage;

static uint32_t accessor(Linkage *link, uint32_t caller, uint32_t owner, uint32_t slot,
                         int set) {
  if (caller == owner) {
    return NONE;
  }
  const ZxModule *m = &link->program->modules[owner];
  if (!set) {
    for (uint32_t j = 0; j < m->export_count; j++) {
      if (m->exports[j].slot == slot) {
        return NONE;
      }
    }
  }
  if (!link->accessors[set][owner]) {
    link->accessors[set][owner] = slots(m->slots);
  }
  uint32_t *entry = &link->accessors[set][owner][slot];
  if (!*entry) {
    link->count[set]++;
    *entry = ++link->next;
  }
  return *entry - 1;
}

#include "ir_registers.h"

static int initializer(const ZxProgram *p, uint32_t i) {
  return p->modules[p->functions[i].module].init == i;
}

static void emit_text(Graph *g, const uint16_t *units, size_t length) {
  if (length > UINT32_MAX / 2) {
    zx_error("ZX01 text too large");
  }
  /* The encoder leaves short buffers untouched. Most records fit in the
   * current allocation, so scan their units for width only once. */
  size_t available = (g->capacity - g->size) * 4;
  uint32_t *words = available ? g->words + g->size : NULL;
  unsigned char *bytes = (unsigned char *)words;
  size_t size =
      available >= length + 4 ? zx01_encode_text(bytes, available, units, length) : 0;
  if (size) {
    g->size += size / 4;
  } else {
    size = zx01_encode_text(NULL, 0, units, length);
    if (!size) {
      zx_error("ZX01 invalid text");
    }
    words = reserve(g, size / 4);
    bytes = (unsigned char *)words;
    if (zx01_encode_text(bytes, size, units, length) != size) {
      zx_error("ZX01 invalid text");
    }
  }
  /* The surrounding tables remain host words until finalization. */
  const uint32_t one = 1;
  if (!*(const unsigned char *)&one) {
    for (size_t i = 0; i < size / 4; i++) {
      words[i] = zx_image_word(bytes + i * 4);
    }
  }
}

static uint32_t intern_ascii(Graph *g, const ZxProgram *p, const char *name,
                             size_t table) {
  size_t n = strlen(name);
  for (uint32_t i = 0; i < p->string_count; i++) {
    ZxHeap *s = p->strings[i].heap;
    if (s->length != n) {
      continue;
    }
    size_t j = 0;
    while (j < n && s->text[j] == (unsigned char)name[j]) {
      j++;
    }
    if (j == n) {
      return i;
    }
  }
  uint32_t id = g->words[table]++;
  if (n > UINT32_MAX / 2) {
    zx_error("ZX01 text too large");
  }
  uint16_t *units = calloc(n ? n : 1, sizeof *units);
  if (!units) {
    zx_error("out of memory");
  }
  for (size_t i = 0; i < n; i++) {
    units[i] = (unsigned char)name[i];
  }
  emit_text(g, units, n);
  free(units);
  return id;
}

/* Code is borrowed unless an operand changes. Each private instruction
 * array has one matching buffer holding all its rewritten arguments. */
typedef struct PrunedProgram {
  ZxProgram program;
  uint32_t **args;
  ZxImageParent *parents;
} PrunedProgram;

static void require_import(uint32_t **imports, uint32_t *interfaces, uint32_t *count,
                           unsigned id, uint32_t name, uint32_t strings) {
  if (id >= 3 || name >= strings) {
    zx_error("invalid host import");
  }
  if (!imports[id][name]) {
    imports[id][name] = 1;
    interfaces[id] = 1;
    ++*count;
  }
}

/* Collect only reachable direct bodies, alongside the register producer.
 * Record word offsets so relocation touches only HOST_BIND operands. */
static void ir_imports(IrWords *body, uint32_t fn, IrWords *sites, uint32_t **imports,
                       uint32_t *interfaces, uint32_t *count, uint32_t strings) {
  IrCursor cursor = {body->words + 1, body->words + body->size};
  for (uint32_t block = 0; block < body->words[0]; ++block) {
    uint32_t params, ops;
    ir_read_block(&cursor, &params, &ops);
    for (uint32_t i = 0; i < ops; ++i) {
      uint32_t op, type, n;
      uint32_t *a = ir_read_op(&cursor, &op, &type, &n);
      if (op != ZX01_HOST_BIND) {
        continue;
      }
      if (n != 1 || type != ZX01_FN) {
        zx_error("invalid IR host binding");
      }
      require_import(imports, interfaces, count, *a >> 30, *a & 0x3fffffff, strings);
      uint32_t *site = ir_reserve(sites, 2);
      site[0] = fn;
      site[1] = (uint32_t)(a - body->words);
    }
  }
  if (cursor.at != cursor.end) {
    zx_error("trailing IR words");
  }
}

/* Only calls and closures carry function IDs. Never relocate a scalar,
 * block ID or value ID just because it has the same bits as a function. */
static void ir_functions(IrWords *body, uint32_t limit, unsigned char *keep,
                         uint32_t *queue, uint32_t *count) {
  IrCursor cursor = {body->words + 1, body->words + body->size};
  for (uint32_t b = 0; b < body->words[0]; ++b) {
    uint32_t params, ops;
    ir_read_block(&cursor, &params, &ops);
    for (uint32_t i = 0; i < ops; ++i) {
      uint32_t op, type, n;
      uint32_t *a = ir_read_op(&cursor, &op, &type, &n);
      if (op != ZX01_CALL && op != ZX01_CLOSURE) {
        continue;
      }
      if (!n || a[0] >= limit) {
        zx_error("invalid IR function reference");
      }
      if (!keep) {
        if (queue[a[0]] == NONE) {
          zx_error("unlinked IR function");
        }
        a[0] = queue[a[0]];
      } else if (!keep[a[0]]) {
        keep[a[0]] = 1;
        queue[(*count)++] = a[0];
      }
    }
  }
  if (cursor.at != cursor.end) {
    zx_error("trailing IR words");
  }
}

/* Every module initializer runs for its side effects, including imports
 * that only register stylesheets. Module numbers and entry/view slots stay
 * fixed. Only functions unreachable from initializers can be removed. */
static PrunedProgram *prune_program(const ZxProgram *p, IrFunction *direct) {
  uint32_t n = p->function_count;
  if (!n) {
    return NULL;
  }
  unsigned char *keep = calloc(n, 1);
  uint32_t *pending = slots(n);
  size_t *words = calloc(n, sizeof *words);
  if (!keep || !words) {
    zx_error("out of memory");
  }
  uint32_t discovered = 0;
  for (uint32_t m = 0; m < p->module_count; m++) {
    uint32_t init = p->modules[m].init;
    if (init < n && !keep[init]) {
      keep[init] = 1;
      pending[discovered++] = init;
    }
  }
  /* The table of parents names the functions that make them. */
  for (uint32_t i = 0; i < p->parent_count; i++) {
    uint32_t init = p->parents[i].initializer;
    if (init < n && !keep[init]) {
      keep[init] = 1;
      pending[discovered++] = init;
    }
  }
  /* Each function enters the queue once. As soon as all have been found,
   * scanning the remaining bodies cannot change the result. */
  for (uint32_t next = 0; next < discovered && discovered < n; next++) {
    uint32_t id = pending[next];
    if (direct && direct[id].body.size) {
      ir_functions(&direct[id].body, n, keep, pending, &discovered);
      continue;
    }
    const ZxFunction *f = &p->functions[id];
    for (uint32_t j = 0; j < f->length; j++) {
      const ZxInstruction *op = &f->code[j];
      if (op->count < 2) {
        continue;
      }
      const uint32_t *function = zx_function_operand(op->op, op->args, op->count);
      if (function) {
        uint32_t target = *function;
        if (target >= n || op->count > SIZE_MAX / sizeof(uint32_t) - words[id]) {
          zx_error("invalid ZX01 function reference");
        }
        words[id] += op->count;
        if (!keep[target]) {
          keep[target] = 1;
          pending[discovered++] = target;
          if (discovered == n) {
            break;
          }
        }
      }
    }
  }
  if (discovered == n) {
    free(keep);
    free(pending);
    free(words);
    return NULL;
  }
  /* Reuse the finished work list for the old-to-new function map. */
  uint32_t *remap = pending, kept = 0;
  for (uint32_t i = 0; i < n; i++) {
    remap[i] = keep[i] ? kept++ : NONE;
  }
  free(keep);
  PrunedProgram *owned = malloc(sizeof *owned);
  ZxFunction *functions = malloc((kept ? kept : 1) * sizeof *functions);
  ZxModule *modules = malloc((p->module_count ? p->module_count : 1) * sizeof *modules);
  if (!owned || !functions || !modules) {
    zx_error("out of memory");
  }
  owned->args = calloc(kept ? kept : 1, sizeof *owned->args);
  if (!owned->args) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < n; i++) {
    if (remap[i] == NONE) {
      continue;
    }
    ZxFunction *f = &functions[remap[i]];
    *f = p->functions[i];
    if (direct) {
      if (direct[i].body.size) {
        ir_functions(&direct[i].body, n, NULL, remap, NULL);
      }
      IrFunction moved = direct[i];
      direct[i] = direct[remap[i]];
      direct[remap[i]] = moved;
    }
    if (!words[i]) {
      continue;
    }
    uint32_t *args = NULL;
    for (uint32_t j = 0; j < f->length; j++) {
      const ZxInstruction *op = &p->functions[i].code[j];
      const uint32_t *ref = zx_function_operand(op->op, op->args, op->count);
      if (!ref || remap[*ref] == *ref) {
        continue;
      }
      if (!args) {
        f->code = malloc(f->length * sizeof *f->code);
        args = malloc(words[i] * sizeof *args);
        if (!f->code || !args) {
          zx_error("out of memory");
        }
        memcpy(f->code, p->functions[i].code, f->length * sizeof *f->code);
        owned->args[remap[i]] = args;
      }
      memcpy(args, op->args, op->count * sizeof *args);
      args[ref - op->args] = remap[*ref];
      f->code[j].args = args;
      args += op->count;
    }
  }
#ifdef ZIRAN_NATIVE
  if (!direct && compiler_c_part.program == p) {
    CPartCode *part = &compiler_c_part;
    uint32_t out = 0;
    for (uint32_t i = 0; i < part->linked; i++) {
      if (remap[i] != NONE) {
        part->original[out++] = part->original[i];
      }
    }
    part->linked = out;
  }
#endif
  free(words);
  for (uint32_t m = 0; m < p->module_count; m++) {
    modules[m] = p->modules[m];
    if (modules[m].init < n) {
      modules[m].init = remap[modules[m].init];
    }
  }
  owned->program = *p;
  owned->program.function_count = kept;
  owned->program.functions = functions;
  owned->program.modules = modules;
  owned->parents = NULL;
  if (p->parent_count) {
    owned->parents = malloc(p->parent_count * sizeof *owned->parents);
    if (!owned->parents) {
      zx_error("out of memory");
    }
    memcpy(owned->parents, p->parents, p->parent_count * sizeof *owned->parents);
    for (uint32_t i = 0; i < p->parent_count; i++) {
      if (owned->parents[i].initializer < n) {
        owned->parents[i].initializer = remap[owned->parents[i].initializer];
      }
    }
    owned->program.parents = owned->parents;
  }
  free(remap);
  return owned;
}

static void free_pruned_program(PrunedProgram *owned) {
  if (!owned) {
    return;
  }
  for (uint32_t i = 0; i < owned->program.function_count; i++) {
    if (owned->args[i]) {
      free(owned->args[i]);
      free(owned->program.functions[i].code);
    }
  }
  free(owned->args);
  free(owned->program.functions);
  free(owned->program.modules);
  free(owned->parents);
  free(owned);
}

/* Resource indices and MIME metadata belong to the Resources table. Only
 * the exact, unpadded payload participates in Bytes interning. */
static uint32_t *emit_payloads(Graph *g, const ZxProgram *p) {
  uint32_t count = p->resource_count;
  size_t table = g->size;
  push(g, 0);
  if (!count) {
    return NULL;
  }
  uint32_t *payload = slots(count), *heads = slots(count), *next = slots(count);
  for (uint32_t i = 0; i < count; i++) {
    const ZxResource *r = &p->resources[i];
    if (r->length > UINT32_MAX) {
      zx_error("ZX01 resource too large");
    }
    /* Sample for bucket selection only, as in the linker. */
    uint32_t hash = (uint32_t)r->length;
    for (uint64_t j = 0, step = r->length / 32 + 1; j < r->length; j += step) {
      hash = (hash ^ r->bytes[j]) * 16777619u;
    }
    uint32_t bucket = hash % count, slot = heads[bucket];
    while (slot) {
      const ZxResource *other = &p->resources[slot - 1];
      if (other->length == r->length &&
          (!r->length || !memcmp(other->bytes, r->bytes, r->length))) {
        break;
      }
      slot = next[slot - 1];
    }
    if (slot) {
      payload[i] = payload[slot - 1];
      continue;
    }
    next[i] = heads[bucket];
    heads[bucket] = i + 1;
    payload[i] = g->words[table]++;
    push(g, r->length);
    for (size_t j = 0; j < r->length; j += 4) {
      uint32_t bits = 0;
      for (size_t k = 0; k < 4 && j + k < r->length; k++) {
        bits |= (uint32_t)r->bytes[j + k] << (8 * k);
      }
      push(g, bits);
    }
  }
  free(next);
  free(heads);
  return payload;
}

/* The table of lines: a list for each function, which is empty when none is known. */
typedef struct {
  Graph lines; /* By instruction of the function being written. */
  Graph steps, bytes;
  size_t length;
  uint32_t line; /* The first line of the last function that has one. */
  int used;
} LineTable;

/* Room for COUNT more bytes after the first SIZE of G. */
static unsigned char *line_bytes(Graph *g, size_t size, size_t count) {
  size_t words = (size + count + 3) / 4;
  if (words > g->size) {
    reserve(g, words - g->size);
  }
  return (unsigned char *)g->words + size;
}

static void emit_lines(LineTable *table) {
  enum { STEP_BYTES = 11, WORD_BYTES = 5 };

  size_t size = 0;
  uint32_t line = 0, after = 0;
  table->steps.size = 0;
  for (uint32_t i = 0; i < table->lines.size; i++) {
    uint32_t next = table->lines.words[i];
    if (!next || next == line || next > ZX01_LINE_MAX) {
      continue;
    }
    if (!line) {
      int32_t step = (int32_t)next - (int32_t)table->line;
      size += zx01_write_u32(line_bytes(&table->steps, size, WORD_BYTES),
                             step < 0 ? 2 * (uint32_t)-step - 1 : 2 * (uint32_t)step);
      table->line = line = next;
    }
    size += zx01_write_line(line_bytes(&table->steps, size, STEP_BYTES), i - after,
                            (int32_t)next - (int32_t)line);
    line = next;
    after = i + 1;
    table->used = 1;
  }
  table->length += zx01_write_u32(line_bytes(&table->bytes, table->length, WORD_BYTES),
                                  (uint32_t)size);
  if (size) {
    memcpy(line_bytes(&table->bytes, table->length, size), table->steps.words, size);
    table->length += size;
  }
  table->lines.size = 0;
}

static void finish_body(Graph *image, Graph *body, LineTable *table, Linkage *link,
                        uint32_t values, uint32_t id, int verify_only) {
  ENCODE_BEGIN(clean);
  IrDeclarations decl = {.program = link->program,
                         .words = image->words,
                         .offsets = link->signature_offsets,
                         .count = link->next,
                         .current = id,
                         .module = image->words[image->size - 4],
                         .imports = link->import_count};
  if (verify_only) {
    ir_graph_pass(body, &table->lines, &link->control, &link->scratch, values, &decl,
                  1);
  } else {
    ir_optimize(body, &table->lines, &link->control, &link->scratch, values, &decl);
  }
  ENCODE_END(clean);
  emit_lines(table);
  size_t frame = image->size - 5;
  ir_pack(image, body);
  image->words[frame] = (uint32_t)((image->size - frame - 1) * 4);
  body->size = 0;
}

/* The signature with these WORDS, added to the table at COUNT when it is new:
   an image stores equal signatures once, whichever functions have them. */
static uint32_t signature(Graph *g, size_t count, const uint32_t *words, uint32_t n) {
  size_t at = count + 1;
  for (uint32_t i = 0; i < g->words[count]; i++) {
    uint32_t size = g->words[at] + 3;
    if (size == n && !memcmp(g->words + at, words, n * sizeof *words)) {
      return i;
    }
    at += size;
  }
  memcpy(reserve(g, n), words, n * sizeof *words);
  return g->words[count]++;
}

/* The signature of the function that reads or writes another module's slot. */
static uint32_t access_signature(Graph *g, size_t count, int set, uint32_t type) {
  uint32_t get_shape[] = {0, type, 0}, set_shape[] = {1, type, ZX01_VOID, 0};
  return set ? signature(g, count, set_shape, 4) : signature(g, count, get_shape, 3);
}

#ifdef ZIRAN_NATIVE
#include "c_part.h"
#endif

CompilerImage zx_encode_graph(const ZxProgram *p, ZxRuntime *runtime, ZxValue android) {
  return zx_encode_ir(p, runtime, android, NULL);
}

CompilerImage zx_encode_ir(const ZxProgram *p, ZxRuntime *runtime, ZxValue android,
                           IrFunction *direct) {
#ifdef ZIRAN_NATIVE
  CPartCode *part = !direct && compiler_c_part.program == p ? &compiler_c_part : NULL;
  PartFrames cache = {0};
  unsigned char *verified = NULL;
  if (part) {
    part_frames_begin(&cache, part);
    if (part->reading) {
      verified = calloc((size_t)p->function_count + 1, 1);
      if (!verified) {
        zx_error("out of memory");
      }
    }
  }
#endif
  ENCODE_BEGIN(prune);
  for (uint32_t i = 0; direct && i < p->function_count; ++i) {
    if (direct[i].body.size && p->functions[i].length) {
      zx_error("duplicate function body");
    }
  }
  PrunedProgram *pruned = prune_program(p, direct);
  ENCODE_END(prune);
  if (pruned) {
    p = &pruned->program;
  }
  uint32_t scoped[3] = {0};
  uint32_t *mime = slots(p->resource_count), *imports[3], interface[3] = {0}, abi = 0,
           import_count = 0;
  for (int i = 0; i < 3; i++) {
    imports[i] = slots(p->string_count);
  }
  Graph graph = {0}, *g = &graph;
  /* Rev 2 marks images that carry the public type descriptor table. Header
     revision and table emission must agree on this one predicate: a rev-1
     reader never reads the table's count word, so emitting it under rev 1
     shifts every table after it by one word. */
  int typed = p->descriptor_words > 0;
  push(g, zx_image_word((const unsigned char *)ZX_IMAGE_MAGIC));
  push(g, typed ? ZX_IMAGE_REV_TYPES : ZX_IMAGE_VERSION);
  push(g, 0);
  push(g, ZX01_FEATURES);

  Linkage link = {.program = p, .next = p->function_count};
  for (int i = 0; i < 2; i++) {
    link.accessors[i] = calloc(p->module_count, sizeof(uint32_t *));
    if (!link.accessors[i]) {
      zx_error("out of memory");
    }
  }
  ENCODE_BEGIN(bind);
  link.bindings = calloc(p->module_count, sizeof *link.bindings);
  if (!link.bindings) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < p->module_count; i++) {
    link.bindings[i] = private_bindings(p, i);
  }
  uint32_t *packs = slots(p->function_count);
  IrWords sites = {0};
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    if (direct && direct[i].body.size) {
      ir_imports(&direct[i].body, i, &sites, imports, interface, &import_count,
                 p->string_count);
    }
    if (fn->result == ZX_RESULT_PACK) {
      packs[i] = 1;
    }
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *op = &fn->code[j];
      switch (op->op) {
      case ZX_OP_VARARGS:
        if (!packs[i]) {
          if (fn->arity) {
            zx_error("ZX01 invalid variadic function");
          }
          packs[i] = 2;
        }
        break;
      case ZX_OP_CLOSURE:
      case ZX_OP_DIRECT:
        check_binding(&link, i, op);
        break;
      case ZX_OP_GLOBAL_SET:
        check_binding(&link, i, op);
        accessor(&link, fn->module, op->args[0], op->args[1], 1);
        break;
      case ZX_OP_GLOBAL_GET:
        accessor(&link, fn->module, op->args[1], op->args[2], 0);
        break;
      case ZX_OP_NATIVE:
      case ZX_OP_SERVICE:
      case ZX_OP_VALUE_SERVICE: {
        int id = zx01_interface(op->op);
        require_import(imports, interface, &import_count, id, op->args[1],
                       p->string_count);
        break;
      }
      default:
        break;
      }
    }
  }
  size_t table = g->size;
  ENCODE_END(bind);
  push(g, p->string_count);
  for (uint32_t i = 0; i < p->string_count; i++) {
    ZxHeap *s = p->strings[i].heap;
    emit_text(g, s->text, s->length);
  }
  if (import_count) {
    abi = intern_ascii(g, p, "1", table);
    for (int i = 0; i < 3; i++) {
      if (interface[i]) {
        interface[i] = intern_ascii(g, p, zx01_interfaces[i], table);
        if (i && android.type == ZX_OBJECT) {
          for (uint32_t j = 0; j < p->string_count; j++) {
            if (imports[i][j] &&
                zx_get(runtime, android, p->strings[j]).type != ZX_VOID) {
              if (!scoped[i]) {
                scoped[i] = intern_ascii(g, p, zx01_android_interfaces[i], table);
              }
              imports[i][j] = 2;
            }
          }
        }
      }
    }
  }
  for (uint32_t i = 0; i < p->resource_count; i++) {
    uint32_t j = 0;
    while (j < i && strcmp(p->resources[i].mime, p->resources[j].mime)) {
      j++;
    }
    mime[i] = j < i ? mime[j] : intern_ascii(g, p, p->resources[i].mime, table);
  }
  uint32_t *payload = emit_payloads(g, p);
  uint32_t *signatures = slots(link.next);
  size_t sig_count = g->size;
  push(g, 0);
  Graph shape = {0};
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    int init = initializer(p, i), pack = init ? 0 : packs[i];
    if (init && (fn->result == ZX_RESULT_ASYNC || fn->arity ||
                 fn->captures != (fn->result == ZX_RESULT_PACK))) {
      zx_error("ZX01 unsupported calling convention");
    }
    uint32_t n = pack ? 1 : fn->arity;
    shape.size = 0;
    uint32_t *fields = reserve(&shape, (size_t)n + 3);
    fields[0] = n;
    for (uint32_t k = 0; k < n; k++) {
      fields[k + 1] = parameter(fn, k);
    }
    fields[n + 1] = init ? ZX01_VOID : typed_result(fn);
    fields[n + 2] = fn->result == ZX_RESULT_ASYNC ? 3 : pack;
    signatures[i] = signature(g, sig_count, shape.words, shape.size);
  }
  free(shape.words);
  static const uint32_t import_shape[] = {1, ZX01_DYN, ZX01_DYN, 1};
  uint32_t packed = import_count ? signature(g, sig_count, import_shape, 4) : NONE;
  /* Number adapters in the same stable order used for body emission. */
  link.next = p->function_count;
  for (int set = 0; set < 2; set++) {
    for (uint32_t i = 0; i < p->module_count; i++) {
      uint32_t *map = link.accessors[set][i];
      for (uint32_t k = 0; map && k < p->modules[i].slots; k++) {
        if (map[k]) {
          map[k] = ++link.next;
          signatures[map[k] - 1] =
              access_signature(g, sig_count, set, module_slot_type(p, i, k));
        }
      }
    }
  }
  /* The public type descriptor table, parsed by the same reader walk that
     takes the signatures table. Rev 1 images carry no table at all. */
  if (typed) {
    push(g, p->descriptor_count);
    for (uint32_t i = 0; i < p->descriptor_words; i++) {
      push(g, p->descriptors[i]);
    }
  }
  link.import_count = import_count;
  push(g, import_count);
  uint32_t id = 0;
  for (int i = 0; i < 3; i++) {
    for (uint32_t j = 0; j < p->string_count; j++) {
      if (imports[i][j]) {
        push(g, imports[i][j] == 2 ? scoped[i] : interface[i]);
        imports[i][j] = ++id;
        push(g, j);
        push(g, abi);
        push(g, packed);
      }
    }
  }
  for (size_t i = 0; i < sites.size; i += 2) {
    uint32_t *symbol = direct[sites.words[i]].body.words + sites.words[i + 1];
    *symbol = imports[*symbol >> 30][*symbol & 0x3fffffff] - 1;
  }
  free(sites.words);
  push(g, p->module_count);
  for (uint32_t i = 0; i < p->module_count; i++) {
    const ZxModule *m = &p->modules[i];
    push(g, m->id);
    push(g, m->init);
    /* Retain the linker's total initializer order as dependency edges. */
    push(g, i ? 1 : 0);
    if (i) {
      push(g, i - 1);
    }
    push(g, m->slots);
    for (uint32_t j = 0; j < m->slots; j++) {
      push(g, m->types && m->types[j] ? m->types[j] : ZX01_DYN);
    }
    push(g, m->export_count);
    for (uint32_t j = 0; j < m->export_count; j++) {
      ZxExport *e = &m->exports[j];
      push(g, e->name);
      push(g, e->slot);
      push(g, e->descriptor);
    }
  }
  uint32_t *offsets = slots(g->words[sig_count]);
  size_t at = sig_count + 1;
  for (uint32_t i = 0; i < g->words[sig_count]; i++) {
    offsets[i] = (uint32_t)at;
    at += g->words[at] + 3;
  }
  link.signature_offsets = slots(link.next);
  for (uint32_t i = 0; i < link.next; i++) {
    link.signature_offsets[i] = offsets[signatures[i]];
  }
  free(offsets);
  push(g, link.next);
  Graph body = {0};
  LineTable listing = {0};
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *fn = &p->functions[i];
    int init = initializer(p, i);
    uint32_t *frame = reserve(g, 5);
    frame[0] = 0; /* Function byte length, filled by finish_body. */
    frame[1] = fn->module;
    frame[2] = fn->name;
    frame[3] = signatures[i];
    frame[4] = init ? 0 : fn->captures;
    if (direct && direct[i].body.size) {
      IrWords saved = listing.lines;
      listing.lines = direct[i].lines;
      finish_body(g, &direct[i].body, &listing, &link, direct[i].values, i, 0);
      direct[i].lines = listing.lines;
      listing.lines = saved;
      continue;
    }
#ifdef ZIRAN_NATIVE
    uint32_t id = part ? part_references(&cache, part, &link, i) : 0;
    if (id && part->reading && part_restore_frame(&cache, id, g, &listing)) {
      verified[i] = 1;
      continue;
    }
    size_t start = g->size, before = listing.length;
    uint32_t line = listing.line;
#endif
    ENCODE_BEGIN(lower);
    int clean = 0;
    uint32_t values = ir_import_registers(&link, i, init, imports, packs, &body,
                                          &listing.lines, &clean);
    ENCODE_END(lower);
    ENCODE_BEGIN(emit);
    finish_body(g, &body, &listing, &link, values, i, clean);
    ENCODE_END(emit);
#ifdef ZIRAN_NATIVE
    if (id && !part->reading) {
      part_save_frame(&cache, id, g, start, &listing, before, line);
    }
#endif
  }
#ifdef ZIRAN_NATIVE
  if (part) {
    free(cache.references.words);
    part->code.data = (unsigned char *)cache.frames.words;
    part->code.length = cache.frames.size * 4;
    compiler_profile_count("library.frames.restored", cache.hits);
  }
#endif
  for (int set = 0; set < 2; set++) {
    for (uint32_t i = 0; i < p->module_count; i++) {
      uint32_t *map = link.accessors[set][i];
      if (!map) {
        continue;
      }
      for (uint32_t k = 0; k < p->modules[i].slots; k++) {
        if (map[k]) {
          uint32_t type = module_slot_type(p, i, k);
          push(g, 0);
          push(g, i);
          push(g, p->modules[i].id);
          push(g, signatures[map[k] - 1]);
          push(g, 0);
          IrSignature entry = {&type, (uint32_t)set};
          IrBuilder builder =
              ir_begin(&body, &link.operands, set ? ZX01_VOID : type, &entry, 1);
          uint32_t param = ir_position(&builder, 0);
          uint32_t args[] = {i, k, param};
          uint32_t value = ir_append(&builder, set ? ZX01_GLOBAL_SET : ZX01_GLOBAL_GET,
                                     set ? ZX01_VOID : type, args, 2 + set);
          ir_return(&builder, value);
          finish_body(g, &body, &listing, &link, ir_finish(&builder), map[k] - 1, 0);
        }
      }
      free(map);
    }
    free(link.accessors[set]);
  }
  for (uint32_t i = 0; i < p->module_count; i++) {
    free(link.bindings[i]);
  }
  free(link.bindings);
  free(body.words);
  free(link.operands.words);
  free(link.scratch.words);
  free(link.control.words);
  free(link.typed.words);
  free(link.words.words);
  free(link.types.words);
  free(packs);
  free(link.signature_offsets);
  free(signatures);
  for (int i = 0; i < 3; i++) {
    free(imports[i]);
  }
  push(g, p->resource_count);
  for (uint32_t i = 0; i < p->resource_count; i++) {
    push(g, mime[i]);
    push(g, payload[i]);
  }
  free(payload);
  free(mime);
  push(g, p->root);
  push(g, p->entry);
  push(g, p->view);
  /* Source anchors use the first instruction of the module initializer.
   * Enumerating functions gives the required ordering even after linking. */
  size_t count = g->size;
  push(g, 0);
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxModule *module = &p->modules[p->functions[i].module];
    if (module->init == i && module->source != module->id) {
      g->words[count]++;
      push(g, i);
      push(g, 0);
      push(g, 0);
      push(g, module->source);
      push(g, 1);
      push(g, 1);
      push(g, 0);
    }
  }
  /* The parents that the image names for kinds of values, sorted by kind. */
  if (p->parent_count) {
    g->words[3] |= ZX01_FEATURE_PARENTS;
    push(g, p->parent_count);
    for (uint32_t i = 0; i < p->parent_count; i++) {
      const ZxImageParent *parent = &p->parents[i];
      if (parent->initializer >= p->function_count) {
        zx_error("no function makes the parent of kind %u", (unsigned)parent->kind);
      }
      push(g, parent->kind);
      push(g, parent->initializer);
      push(g, parent->base);
      push(g, parent->name_count);
      for (uint32_t j = 0; j < parent->name_count; j++) {
        push(g, parent->names[j]);
      }
    }
  }
  const uint32_t one = 1;
  if (listing.used) {
    g->words[3] |= ZX01_FEATURE_LINES;
    push(g, (uint32_t)listing.length);
    size_t words = (listing.length + 3) / 4;
    unsigned char *bytes = line_bytes(&listing.bytes, listing.length, 3);
    memset(bytes, 0, 3);
    /* The encoded line table is already in wire order, including padding. */
    uint32_t *dest = reserve(g, words);
    if (*(const unsigned char *)&one) {
      memcpy(dest, listing.bytes.words, words * 4);
    } else {
      for (size_t i = 0; i < words; i++) {
        dest[i] = zx_image_word((unsigned char *)listing.bytes.words + 4 * i);
      }
    }
  }
  free(listing.lines.words);
  free(listing.steps.words);
  free(listing.bytes.words);
  g->words[2] = g->size * 4;
  unsigned char *data = (unsigned char *)g->words;
  if (!*(const unsigned char *)&one) {
    for (size_t i = 0; i < g->size; i++) {
      uint32_t x = g->words[i];
      for (int j = 0; j < 4; j++) {
        data[4 * i + j] = x >> (8 * j);
      }
    }
  }
  ZxRuntime verifier = {0};
  ENCODE_BEGIN(verify);
#ifdef ZIRAN_NATIVE
  if (verified) {
    /* The first build eagerly verified the saved bodies and all their local
     * references. The checked resident reader validates the new tables and
     * initializers, then we decode every newly emitted body and adapter. */
    zx_load_resident(&verifier, data, g->size * 4, NULL);
    for (uint32_t i = 0; i < verifier.program.function_count; i++) {
      if (i >= p->function_count || !verified[i]) {
        zx_ready_function(&verifier, i);
      }
    }
    free(verified);
  } else
#endif
  {
    zx_load(&verifier, data, g->size * 4);
  }
  ENCODE_END(verify);
  compiler_dispose(&verifier);
  free_pruned_program(pruned);
  return (CompilerImage){data, g->size * 4, g->capacity * 4};
}
