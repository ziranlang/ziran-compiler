/* Emit target-independent LLVM IR from the verified, reopened ZX graph.
 * Each body has its own CFG. Keep target ABI details in zx/compiled.c. */
#include "native_emit.h"
#include "../../../platform/files.h"
#include "../../../zx/heap.h"
#include "../../../zx/i32.h"
#include "../../../zx/typed.h"
#include "../../../zx/ops01.h"
#include "../typed_calls.h"
#include "../../../zx/sha256.h"
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "unit_names.h"
#include "register_dead.h"

static const char *const names[] = {
#define ZX_INSTRUCTION(name, id, count, ...) [id] = #name,
#include "../../../zx/instructions.def"
#undef ZX_INSTRUCTION
};

static void bytes(FILE *out, const char *name, const unsigned char *data, size_t n) {
  const char hex[] = "0123456789ABCDEF";
  fprintf(out, "@%s = hidden constant [%zu x i8] c\"", name, n);
  for (size_t i = 0; i < n;) {
    char buffer[3072];
    size_t used = 0;
    while (i < n && used < sizeof buffer) {
      unsigned x = data[i++];
      buffer[used++] = '\\';
      buffer[used++] = hex[x >> 4];
      buffer[used++] = hex[x & 15];
    }
    fwrite(buffer, 1, used, out);
  }
  fputs("\"\n", out);
}

enum { WORD_NONE = 0, WORD_I32 = 1, WORD_U32 = 2, WORD_BOTH = 3 };

typedef struct {
  unsigned char known;
  unsigned char tag;
  unsigned char is_const;
  unsigned char word;
  unsigned char fits_i64;
  unsigned char has_i32;
  uint32_t i32_id;
  uint32_t target; /* Capture-free function identity, plus one. */
  uint32_t text;   /* String constant, plus one. */
  uint32_t
      member;     /* Function stored under the name this value was read by, plus one. */
  uint32_t table; /* Operation of a Map or Set of that name, plus one. */
  uint64_t bits;
} RegFact;

typedef struct {
  const ZxProgram *program;
  uint32_t **bindings;
  const uint32_t *runtime_ids;
  const CompilerNativeBinding *hints;
  uint32_t hint_count;
  const unsigned char *selected, *typed;
  unsigned char *scalar, *number_result;
  struct StorageTargets *storage;
  const struct UnlikelyWays *unlikely;
  FILE *unit_bindings;
  int leaf;
  int narrow;        /* Every register and constant number fits 16 bits. */
  int hidden_locals; /* Nothing in the program can look at a frame's locals. */
} NativeCalls;

/* The binding unit owns image-wide indices. ThinLTO folds these constants
 * while unchanged module bitcode remains independent of image relocation. */
static const char *runtime_operand(FILE *out, const NativeCalls *calls, uint32_t id,
                                   uint32_t site, char text[64]) {
  if (!calls || !calls->unit_bindings) {
    snprintf(text, 64, "%u", id);
  } else {
    snprintf(text, 64, "%%runtime_%u", site);
    fprintf(out, "  %s = load i32, ptr @zx_runtime_id_%u\n", text, id);
  }
  return text;
}

/* Units repeat the helpers and paths they use. The linker keeps one of each. */
static const char *shared_linkage(const NativeCalls *calls) {
  return calls && calls->unit_bindings ? "linkonce_odr hidden" : "internal";
}

/* The operand words of one function that helpers read. NEXT chains the positions
 * whose first two words share a hash; FIRST holds each chain's newest one, and
 * SINGLE the newest position of a word. Positions are stored plus one. */
typedef struct {
  uint32_t *words, *next, *first, *single;
  uint32_t count, capacity, mask;
} OperandTable;

typedef struct {
  FILE *out;
  const NativeCalls *calls;
  const ZxFunction *f;
  uint32_t id;
  RegFact *facts;
  int uses_dense_slot;
  uint32_t *field_sites; /* Instructions that remember a record field. */
  uint32_t field_count, field_capacity;
  uint32_t byte_store;
  const ZxInstruction *line;
  uint32_t line_offset;
  /* A line from the function's table is pending in the same way. STORED is the one that
     the frame has on every path to this point, or 0. */
  ZxInstruction listed;
  uint32_t stored;

  /* By label: the line that the jumps written so far leave in the frame, and how many
     are still to come. NULL when others can enter the body as well. */
  struct LineEdge {
    uint32_t line, left;
  } *line_edges;

  OperandTable operands;
  OperandTable indices; /* Words that only generated helpers read. */
  int storage_path, loop_path, leaf_path;
  const struct TextAppends *appends;
  const uint32_t *reader; /* The later call that names each constant itself. */
  uint32_t *pending;      /* Per register: the load its call still has to name. */
  uint64_t path_cells;    /* Captured variables a path keeps in registers. */
  uint32_t homes;         /* Registers at the end of F that live in the body. */
  const uint32_t *slots;  /* The frame register each of them stands for. */
  uint32_t copies;        /* Copies between a home and the frame so far. */
  uint32_t at;            /* The operation being written, */
  int slow;               /* and whether on a way it rarely takes. */
  uint32_t memory_pc;     /* First memory access in this block, plus one. */
  uint32_t runtime_end;   /* One past the last operation the runtime always runs. */
  unsigned char *resume;  /* Where a fast loop may hand over. */
  int has_borrow;
  ZxInstruction wire; /* An operation with its homes back in the frame. */
} Emitter;

/* Registers of the frame come first, then homes for numbers. */
static uint32_t frame_registers(const Emitter *e) {
  return e->f->registers - e->homes;
}

static void address(const Emitter *e, uint32_t pc, const char *name, uint32_t reg) {
  uint32_t frame = frame_registers(e);
  int home = reg >= frame && e->homes;
  fprintf(e->out, "  %%%s%u = getelementptr %%Value, ptr %%%s, i32 %u\n", name, pc,
          home ? "homes" : "regs", home ? reg - frame : reg);
}

static void operands_dispose(OperandTable *t) {
  free(t->words);
  free(t->next);
  free(t->first);
  free(t->single);
}

static uint32_t operand_hash(uint32_t a, uint32_t b) {
  uint32_t hash = (a * 0x9e3779b1u ^ b) * 0x85ebca6bu;
  return hash ^ hash >> 15;
}

static void operands_reserve(OperandTable *t, const ZxFunction *f, uint32_t count) {
  if (!t->first) {
    t->mask = 15;
    while (t->mask < f->length && t->mask < UINT32_MAX / 4) {
      t->mask = t->mask * 2 + 1;
    }
    t->first = calloc((size_t)t->mask + 1, sizeof *t->first);
    t->single = calloc((size_t)t->mask + 1, sizeof *t->single);
  }
  if (count > (uint32_t)INT32_MAX / 2 - t->count) {
    zx_error("native operand limit");
  }
  if (t->count + count > t->capacity) {
    t->capacity = (t->count + count) * 2;
    t->words = realloc(t->words, t->capacity * sizeof *t->words);
    t->next = realloc(t->next, t->capacity * sizeof *t->next);
  }
  if (!t->first || !t->single || (t->capacity && (!t->words || !t->next))) {
    zx_error("out of memory");
  }
}

/* Only helper calls read operand words. Collect them in emission order, including
 * both sides of guarded operations, and reuse words that are already there. LLVM
 * permits the constant definition to follow its uses, so directly lowered
 * operations need no slots. */
static uint32_t pooled(OperandTable *t, const Emitter *e, const ZxInstruction *op) {
  enum { OPERAND_PROBES = 64 };

  uint32_t count = op->count;
  operands_reserve(t, e->f, count);
  uint32_t at = 0;
  if (count == 1) {
    at = t->single[operand_hash(op->args[0], 0) & t->mask];
    if (at && t->words[at - 1] == op->args[0]) {
      return at - 1;
    }
  } else if (count) {
    at = t->first[operand_hash(op->args[0], op->args[1]) & t->mask];
    for (int probe = 0; at && probe < OPERAND_PROBES; probe++, at = t->next[at - 1]) {
      if (count <= t->count - (at - 1) &&
          !memcmp(t->words + at - 1, op->args, count * sizeof *op->args)) {
        return at - 1;
      }
    }
  }
  uint32_t offset = t->count;
  for (uint32_t i = 0; i < count; i++) {
    uint32_t place = t->count++, word = op->args[i];
    t->words[place] = word;
    t->next[place] = 0;
    t->single[operand_hash(word, 0) & t->mask] = place + 1;
    if (place) {
      uint32_t *first = &t->first[operand_hash(t->words[place - 1], word) & t->mask];
      t->next[place - 1] = *first;
      *first = place;
    }
  }
  return offset;
}

static uint32_t operands(Emitter *e, const ZxInstruction *op) {
  return pooled(&e->operands, e, op);
}

/* Generated helpers read register and constant numbers in half the space when
 * all fit. declarations() writes these helpers and must get the calls that the
 * bodies use, or both would disagree about the width. */
static int narrow_indices(const NativeCalls *calls) {
  return calls && calls->narrow;
}

static const char *index_type(const NativeCalls *calls) {
  return narrow_indices(calls) ? "i16" : "i32";
}

/* The place of WORDS in the function's index table, as a call argument. */
static void index_operand(Emitter *e, const uint32_t *words, uint32_t count) {
  ZxInstruction op = {.args = (uint32_t *)words, .count = count};
  uint32_t at = pooled(&e->indices, e, &op);
  fprintf(e->out, "ptr getelementptr (%s, ptr @%sindices%u, i32 %u)",
          index_type(e->calls),
          e->loop_path      ? "loop_"
          : e->storage_path ? "path_"
          : e->leaf_path    ? "leaf_"
                            : "",
          e->id, at);
}

enum { OPERAND_READS = 1, OPERAND_WRITES = 2 };

static int copy_operand(const ZxInstruction *op, uint32_t k);

/* Copy a number between its home and the frame, and return its frame register. */
static uint32_t frame_copy(Emitter *e, uint32_t reg, int save) {
  uint32_t frame = frame_registers(e);
  if (!e->homes || reg < frame) {
    return reg;
  }
  uint32_t slot = e->slots[reg - frame], n = e->copies++;
  fprintf(e->out,
          "  %%home%u = getelementptr %%Value, ptr %%homes, i32 %u\n"
          "  %%slot_%u = getelementptr %%Value, ptr %%regs, i32 %u\n"
          "  call void @zx_value_copy(ptr %%%s%u, ptr %%%s%u)\n",
          n, reg - frame, n, slot, save ? "slot_" : "home", n, save ? "home" : "slot_",
          n);
  return slot;
}

/* Write the numbers OP reads to the frame and name frame registers only. */
static const ZxInstruction *frame_operands(Emitter *e, const ZxInstruction *op) {
  if (!e->homes || !op->count) {
    return op;
  }
  uint32_t *words = realloc(e->wire.args, op->count * sizeof *words);
  if (!words) {
    zx_error("out of memory");
  }
  e->wire = (ZxInstruction){.op = op->op, .count = op->count, .args = words};
  for (uint32_t k = 0; k < op->count; k++) {
    int role = copy_operand(op, k);
    words[k] = role <= 0 ? op->args[k]
               : role & OPERAND_WRITES
                   ? frame_registers(e) <= op->args[k]
                         ? e->slots[op->args[k] - frame_registers(e)]
                         : op->args[k]
                   : frame_copy(e, op->args[k], 1);
  }
  return &e->wire;
}

/* Bring a number that the runtime wrote for OP to its home. */
static void frame_result(Emitter *e, const ZxInstruction *op) {
  if (e->homes && op->count && copy_operand(op, 0) == OPERAND_WRITES) {
    frame_copy(e, op->args[0], 0);
  }
}

static void runtime_runs(Emitter *e) {
  if (!e->slow) {
    e->runtime_end = e->at + 1;
  }
}

/* Name the operand words of an instruction for a helper all call sites share. */
static void shared_call(Emitter *e, const ZxInstruction *op, const char *helper) {
  runtime_runs(e);
  op = frame_operands(e, op);
  fprintf(e->out,
          "  call void @%s(ptr %%ctx, ptr %%regs, ptr getelementptr (i32, ptr "
          "@args%u, i32 %u), i32 %u",
          helper, e->id, operands(e, op), op->count);
}

static void operation(Emitter *e, const ZxInstruction *op) {
  if (e->storage_path) {
    /* Dynamic arithmetic and storage helpers can allocate or call user code.
     * Exit before them. Leave a fresh unreachable block for the common
     * emitter's continuation, which the optimizer removes. */
    fprintf(e->out, "  br label %%reject\nunused%u:\n", (uint32_t)(op - e->f->code));
    return;
  }
  if (e->byte_store) {
    /* Arithmetic guard exits may coerce through user code or detach a view. */
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  runtime_runs(e);
  const ZxInstruction *wire = frame_operands(e, op);
  fprintf(e->out,
          "  call void @zx_op_%s(ptr %%ctx, ptr getelementptr (i32, ptr @args%u, i32 "
          "%u), i32 %u)\n",
          names[op->op], e->id, operands(e, wire), op->count);
  frame_result(e, op);
}

/* The way an operation rarely takes. A loop whose operations need the runtime
 * only here has no collection point of its own. Numbers alone allocate nothing. */
static void slow_operation(Emitter *e, const ZxInstruction *op) {
  int slow = e->slow;
  e->slow = 1;
  operation(e, op);
  e->slow = slow;
  if (e->homes && !e->storage_path && op->op != ZX_OP_I32_ARGUMENT &&
      op->op != ZX_OP_TYPED_CONVERT) {
    fputs("  call void @zx_ir_poll(ptr %ctx)\n", e->out);
  }
}

/* Read constants, module slots and captures in place, and store the source
   line, through the prefix every native call context starts with. These
   operations cannot grow the heap or call user code, so they need no poll. */
static void context_reads(FILE *out, const NativeCalls *calls) {
  _Static_assert(
      sizeof(size_t) == sizeof(void *) && offsetof(ZxNativeContext, frame) == 0 &&
          offsetof(ZxNativeContext, modules) ==
              offsetof(ZxNativeContext, strings) + sizeof(void *) &&
          offsetof(ZxFrame, registers) ==
              offsetof(ZxFrame, closure) + sizeof(ZxValue) &&
          offsetof(ZxFrame, line) == offsetof(ZxFrame, locals) + sizeof(void *) + 8 &&
          offsetof(ZxFrame, stack_used) + sizeof(size_t) == offsetof(ZxFrame, native) &&
          offsetof(ZxFrame, root_pc) == offsetof(ZxFrame, native) + sizeof(uint32_t) &&
          offsetof(ZxNativeContext, strings) == sizeof(ZxFrame),
      "update the LLVM call context for this frame layout");
  _Static_assert(offsetof(ZxModule, globals) == 16 + sizeof(void *) &&
                     sizeof(ZxModule) == 16 + 4 * sizeof(void *),
                 "update the LLVM module layout");
  _Static_assert(offsetof(ZxHeap, builtin) == sizeof(void *) + 2 &&
                     offsetof(ZxHeap, function) == sizeof(void *) + 4 &&
                     offsetof(ZxHeap, length) == sizeof(void *) + 8 &&
                     offsetof(ZxHeap, items) == 4 * sizeof(void *) + 8,
                 "update the LLVM closure layout");
  fprintf(out,
          "define internal i32 @zx_index(ptr %%table, i32 %%n) alwaysinline {\n"
          "  %%p = getelementptr %s, ptr %%table, i32 %%n\n"
          "  %%word = load %s, ptr %%p\n"
          "  %%index = %s\n"
          "  ret i32 %%index\n}\n",
          index_type(calls), index_type(calls),
          narrow_indices(calls) ? "zext i16 %word to i32" : "add i32 %word, 0");
  /* root_pc fits in the former tail padding on 64-bit hosts, but moves
     the string and module tables on wasm32. Keep it in the target IR. */
  fputs("@zx_undefined = private unnamed_addr constant %Value zeroinitializer\n"
        "%Frame = type {ptr, %Value, ptr, ptr, i32, i32, i32, ptr, ptr, ptr, ptr, i32, "
        "i32}\n"
        "%Context = type {%Frame, ptr, ptr, ptr}\n"
        "%Run = type {ptr, ptr, ptr, ptr}\n"
        "%Shape = type {ptr, ptr, ptr, i32, i32}\n"
        "%Texts = type {i32, i32, [128 x ptr], [64 x %Run], [64 x %Shape]}\n"
        "%Module = type {i32, i32, i32, i32, ptr, ptr, ptr, i32}\n"
        "%Heap = type {ptr, i16, i16, i32, ptr, ptr, ptr, ptr}\n"
        "define internal void @zx_load_string(ptr %ctx, ptr %d, ptr %ops) alwaysinline "
        "{\n"
        "  %i = call i32 @zx_index(ptr %ops, i32 0)\n"
        "  %p = getelementptr %Context, ptr %ctx, i32 0, i32 1\n"
        "  %strings = load ptr, ptr %p\n"
        "  %s = getelementptr %Value, ptr %strings, i32 %i\n"
        "  call void @zx_value_copy(ptr %d, ptr %s)\n"
        "  ret void\n}\n"
        "define internal void @zx_load_slot(ptr %ctx, ptr %d, i32 %m, i32 %i) "
        "alwaysinline {\n"
        "  %p = getelementptr %Context, ptr %ctx, i32 0, i32 2\n"
        "  %modules = load ptr, ptr %p\n"
        "  %g = getelementptr %Module, ptr %modules, i32 %m, i32 5\n"
        "  %slots = load ptr, ptr %g\n"
        "  %s = getelementptr %Value, ptr %slots, i32 %i\n"
        "  call void @zx_value_copy(ptr %d, ptr %s)\n"
        "  ret void\n}\n"
        "define internal void @zx_load_global(ptr %ctx, ptr %d, ptr %ops) alwaysinline "
        "{\n"
        "  %m = call i32 @zx_index(ptr %ops, i32 0)\n"
        "  %i = call i32 @zx_index(ptr %ops, i32 1)\n"
        "  call void @zx_load_slot(ptr %ctx, ptr %d, i32 %m, i32 %i)\n"
        "  ret void\n}\n"
        "define internal void @zx_set_line(ptr %ctx, ptr %ops) alwaysinline {\n"
        "  %line = load i32, ptr %ops\n"
        "  %p = getelementptr %Context, ptr %ctx, i32 0, i32 0, i32 6\n"
        "  store i32 %line, ptr %p\n"
        "  ret void\n}\n",
        out);
  fprintf(out,
          "define internal void @zx_load_capture(ptr %%ctx, ptr %%d, ptr %%ops) "
          "alwaysinline {\n"
          "entry:\n"
          "  %%i = call i32 @zx_index(ptr %%ops, i32 1)\n"
          "  %%p = getelementptr %%Context, ptr %%ctx, i32 0, i32 0, i32 1, i32 1\n"
          "  %%closure = load ptr, ptr %%p\n"
          "  %%ip = getelementptr %%Heap, ptr %%closure, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%item = getelementptr %%Value, ptr %%items, i32 %%i\n"
          "  %%tag = load i32, ptr %%item\n"
          "  %%cell = icmp eq i32 %%tag, %u\n"
          "  br i1 %%cell, label %%read, label %%bad, !prof !8\n"
          "bad:\n"
          "  call void @zx_shared_capture(ptr %%ctx, ptr %%ops)\n"
          "  ret void\n"
          "read:\n"
          "  %%hp = getelementptr %%Value, ptr %%item, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%hp\n"
          "  %%vp = getelementptr %%Heap, ptr %%heap, i32 0, i32 7\n"
          "  %%value = load ptr, ptr %%vp\n"
          "  call void @zx_value_copy(ptr %%d, ptr %%value)\n"
          "  ret void\n}\n",
          ZX_CELL);
  fprintf(out,
          "define internal i32 @zx_closure_runs(ptr %%a, i32 %%id) alwaysinline {\n"
          "entry:\n"
          "  %%tag = load i32, ptr %%a\n"
          "  %%function = icmp eq i32 %%tag, %u\n"
          "  br i1 %%function, label %%check, label %%other, !prof !8\n"
          "other:\n  ret i32 0\n"
          "check:\n"
          "  %%hp = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%hp\n"
          "  %%bp = getelementptr %%Heap, ptr %%heap, i32 0, i32 2\n"
          "  %%kind = load i16, ptr %%bp\n"
          "  %%fp = getelementptr %%Heap, ptr %%heap, i32 0, i32 3\n"
          "  %%target = load i32, ptr %%fp\n"
          "  %%closure = icmp eq i16 %%kind, %d\n"
          "  %%same = icmp eq i32 %%target, %%id\n"
          "  %%both = and i1 %%closure, %%same\n"
          "  %%result = zext i1 %%both to i32\n"
          "  ret i32 %%result\n}\n"
          "define internal ptr @zx_capture_place(ptr %%callee, i32 %%i) "
          "alwaysinline {\n"
          "entry:\n"
          "  %%p = getelementptr %%Value, ptr %%callee, i32 0, i32 1\n"
          "  %%closure = load ptr, ptr %%p\n"
          "  %%ip = getelementptr %%Heap, ptr %%closure, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%item = getelementptr %%Value, ptr %%items, i32 %%i\n"
          "  %%tag = load i32, ptr %%item\n"
          "  %%cell = icmp eq i32 %%tag, %u\n"
          "  br i1 %%cell, label %%read, label %%bad, !prof !8\n"
          "bad:\n  ret ptr null\n"
          "read:\n"
          "  %%hp = getelementptr %%Value, ptr %%item, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%hp\n"
          "  %%vp = getelementptr %%Heap, ptr %%heap, i32 0, i32 7\n"
          "  %%value = load ptr, ptr %%vp\n"
          "  ret ptr %%value\n}\n"
          "define internal i1 @zx_read_capture(ptr %%callee, ptr %%d, ptr %%ops) "
          "alwaysinline {\n"
          "entry:\n"
          "  %%i = call i32 @zx_index(ptr %%ops, i32 1)\n"
          "  %%p = getelementptr %%Value, ptr %%callee, i32 0, i32 1\n"
          "  %%closure = load ptr, ptr %%p\n"
          "  %%ip = getelementptr %%Heap, ptr %%closure, i32 0, i32 7\n"
          "  %%items = load ptr, ptr %%ip\n"
          "  %%item = getelementptr %%Value, ptr %%items, i32 %%i\n"
          "  %%tag = load i32, ptr %%item\n"
          "  %%cell = icmp eq i32 %%tag, %u\n"
          "  br i1 %%cell, label %%read, label %%bad, !prof !8\n"
          "bad:\n  ret i1 false\n"
          "read:\n"
          "  %%hp = getelementptr %%Value, ptr %%item, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%hp\n"
          "  %%vp = getelementptr %%Heap, ptr %%heap, i32 0, i32 7\n"
          "  %%value = load ptr, ptr %%vp\n"
          "  call void @zx_value_copy(ptr %%d, ptr %%value)\n"
          "  ret i1 true\n}\n",
          ZX_FUNCTION, ZX_HEAP_CLOSURE, ZX_CELL, ZX_CELL);
  fprintf(out,
          "define internal i32 @zx_closure_is(ptr %%a, i32 %%id) alwaysinline {\n"
          "entry:\n"
          "  %%tag = load i32, ptr %%a\n"
          "  %%function = icmp eq i32 %%tag, %u\n"
          "  br i1 %%function, label %%check, label %%other, !prof !8\n"
          "other:\n  ret i32 0\n"
          "check:\n"
          "  %%hp = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%hp\n"
          "  %%bp = getelementptr %%Heap, ptr %%heap, i32 0, i32 2\n"
          "  %%kind = load i16, ptr %%bp\n"
          "  %%fp = getelementptr %%Heap, ptr %%heap, i32 0, i32 3\n"
          "  %%target = load i32, ptr %%fp\n"
          "  %%lp = getelementptr %%Heap, ptr %%heap, i32 0, i32 4\n"
          "  %%captures = load ptr, ptr %%lp\n"
          "  %%closure = icmp eq i16 %%kind, %d\n"
          "  %%same = icmp eq i32 %%target, %%id\n"
          "  %%free = icmp eq ptr %%captures, null\n"
          "  %%both = and i1 %%closure, %%same\n"
          "  %%all = and i1 %%both, %%free\n"
          "  %%result = zext i1 %%all to i32\n"
          "  ret i32 %%result\n}\n",
          ZX_FUNCTION, ZX_HEAP_CLOSURE);
}

/* Copy a constant, module slot or capture when its operands are in range. The
   runtime operation reports the others. The operand table keeps image-wide
   numbers out of a separately compiled unit. */
static int context_read(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  const uint32_t *a = op->args;
  const ZxProgram *p = e->calls ? e->calls->program : NULL;
  if (!p || a[0] >= e->f->registers) {
    return 0;
  }
  const char *read = NULL;
  if (op->op == ZX_OP_STRING && a[1] < p->string_count) {
    read = "string";
  } else if (op->op == ZX_OP_GLOBAL_GET && a[1] < p->module_count &&
             a[2] < p->modules[a[1]].slots) {
    read = "global";
  } else if (op->op == ZX_OP_CAPTURE_GET && a[1] < e->f->captures) {
    read = "capture";
  }
  if (!read) {
    return 0;
  }
  address(e, pc, "d", a[0]);
  fprintf(e->out, "  call void @zx_load_%s(ptr %%ctx, ptr %%d%u, ", read, pc);
  /* A failed capture read names its register; the others need only the source. */
  uint32_t skipped = op->op != ZX_OP_CAPTURE_GET;
  index_operand(e, a + skipped, op->count - skipped);
  fputs(")\n", e->out);
  return 1;
}

static void emit_line_call(Emitter *e) {
  /* Several guard exits can refer to the same pending source line. */
  if (e->line_offset == UINT32_MAX) {
    e->line_offset = operands(e, e->line);
  }
  fprintf(
      e->out,
      "  call void @zx_set_line(ptr %%ctx, ptr getelementptr (i32, ptr @args%u, i32 "
      "%u))\n",
      e->id, e->line_offset);
}

static void flush_line(Emitter *e) {
  if (e->line) {
    emit_line_call(e);
    e->stored = e->line->args[0];
    e->line = NULL;
  }
}

/* No error and no call comes from these, so nothing asks for their line. */
static int silent_operation(uint32_t op) {
  switch (op) {
  case ZX_OP_UNDEFINED:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_STRING:
  case ZX_OP_NULL:
  case ZX_OP_MOVE:
  case ZX_OP_CLEAR:
  case ZX_OP_ARGUMENT:
  case ZX_OP_VARARGS:
  case ZX_OP_LOCAL_GET:
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_GLOBAL_SET:
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_CELL_LOCAL:
  case ZX_OP_CELL_CAPTURE:
  case ZX_OP_CLOSURE:
  case ZX_OP_ARRAY:
  case ZX_OP_OBJECT:
  case ZX_OP_BUILTIN:
    return 1;
  default:
    return 0;
  }
}

/* Makes the line of the instruction at PC pending when the table has a new one. */
static void list_line(Emitter *e, uint32_t pc) {
  if (silent_operation(e->f->code[pc].op)) {
    if (e->line == &e->listed) {
      e->line = NULL;
    }
    return;
  }
  uint32_t *line = e->f->code_lines ? e->f->code_lines + pc : NULL;
  if (line && *line == e->stored) {
    e->line = NULL;
  } else if (line && *line && (!e->line || e->line->args[0] != *line)) {
    e->listed = (ZxInstruction){ZX_OP_LINE, 1, line};
    e->line = &e->listed;
    e->line_offset = UINT32_MAX;
  }
}

/* The end of a straight run. The next one lists its lines itself. */
static void end_line(Emitter *e) {
  if (e->line != &e->listed) {
    flush_line(e);
  }
  e->line = NULL;
}

/* Counts the jumps to each label. */
static struct LineEdge *line_edges(const ZxFunction *f) {
  struct LineEdge *edges = calloc((size_t)f->length + 1, sizeof *edges);
  if (!edges) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP) {
      edges[op->args[0]].left++;
    } else if (op->op == ZX_OP_BRANCH) {
      edges[op->args[1]].left++;
      edges[i + 1].left++;
    }
  }
  for (uint32_t i = 0; i <= f->length; i++) {
    edges[i].line = UINT32_MAX; /* No jump has been written. */
  }
  return edges;
}

static uint32_t join_lines(uint32_t a, uint32_t b) {
  return a == UINT32_MAX ? b : a == b ? a : 0;
}

/* A jump to the label at PC. */
static void leave_line(Emitter *e, uint32_t pc) {
  if (e->line_edges) {
    struct LineEdge *edge = e->line_edges + pc;
    edge->line = join_lines(edge->line, e->stored);
    edge->left -= edge->left != 0;
  }
}

/* The label at PC. A jump that is still to come can bring any line. */
static void enter_line(Emitter *e, uint32_t pc, int falls) {
  uint32_t line = UINT32_MAX;
  if (e->line_edges && pc && !e->line_edges[pc].left && !(e->resume && e->resume[pc])) {
    line = e->line_edges[pc].line;
    if (falls) {
      line = join_lines(line, e->stored);
    }
  }
  e->stored = line == UINT32_MAX ? 0 : line;
}

static int bound_path(const NativeCalls *calls, uint32_t id, int loops);

static void emit_table(const Emitter *e, const OperandTable *t, const char *name,
                       const char *type, int bound) {
  if (!t->first) {
    return;
  }
  /* A frameless path reads a table of its own: the body and the path can be
     emitted into different units. */
  char table[24];
  snprintf(table, sizeof table, "%s%s",
           e->loop_path      ? "loop_"
           : e->storage_path ? "path_"
           : e->leaf_path    ? "leaf_"
                             : "",
           name);
  FILE *out = e->calls && e->calls->unit_bindings ? e->calls->unit_bindings : e->out;
  if (out != e->out) {
    fprintf(e->out, "@%s%u = external hidden constant [%u x %s]\n", table, e->id,
            t->count, type);
    if (bound) {
      return;
    }
  }
  fprintf(out, "@%s%u = %sconstant [%u x %s] [", table, e->id,
          out == e->out ? "private unnamed_addr " : "hidden ", t->count, type);
  for (uint32_t i = 0; i < t->count; i++) {
    fprintf(out, "%s%s %u", i ? "," : "", type, t->words[i]);
  }
  fputs("]\n", out);
}

static void emit_operands(const Emitter *e) {
  int bound = e->storage_path && e->calls && e->calls->unit_bindings &&
              (e->operands.first || e->indices.first) &&
              bound_path(e->calls, e->id, e->loop_path);
  emit_table(e, &e->operands, "args", "i32", bound);
  emit_table(e, &e->indices, "indices", index_type(e->calls), bound);
}

static void invalidate_all(Emitter *e) {
  memset(e->facts, 0, (e->f->registers ? e->f->registers : 1) * sizeof *e->facts);
}

static void clear_fact(Emitter *e, uint32_t reg) {
  if (reg < e->f->registers) {
    e->facts[reg] = (RegFact){0};
  }
}

static RegFact get_fact(const Emitter *e, uint32_t reg) {
  return reg < e->f->registers ? e->facts[reg] : (RegFact){0};
}

static int const_word(uint64_t bits, uint32_t *out) {
  double x;
  memcpy(&x, &bits, sizeof x);
  if (x >= -0x1p63 && x < 0x1p63) {
    *out = (uint32_t)(int64_t)x;
    return 1;
  }
  return 0;
}

static RegFact fact_number_const(uint64_t bits) {
  RegFact fact = {.known = 1, .tag = ZX_NUMBER, .is_const = 1, .bits = bits};
  double x;
  memcpy(&x, &bits, sizeof x);
  if (!(x == 0.0 && signbit(x))) {
    uint32_t w;
    if (const_word(bits, &w)) {
      if (x == (double)zx_i32_signed(w)) {
        fact.word |= WORD_I32;
      }
      if (x == (double)w) {
        fact.word |= WORD_U32;
      }
    }
  }
  return fact;
}

/* Tags, word ranges and guarded closure candidates cross control-flow edges. A register
 * still lives in the frame, with no LLVM temporary, literal or borrowed pointer carried
 * from a predecessor. Intersecting facts keeps exactly the common proofs. */
enum {
  FLOW_WORD_SHIFT = 3,
  FLOW_BOOL = 1,
  FLOW_NUMBER = 2,
  FLOW_FITS = FLOW_NUMBER | 4,
  FLOW_SIGNED = FLOW_FITS | (WORD_I32 << FLOW_WORD_SHIFT),
  FLOW_UNSIGNED = FLOW_FITS | (WORD_U32 << FLOW_WORD_SHIFT)
};

/* A register holds at most one of these: a function identity, a string constant
 * or a value read by a name that only one function is stored under. */
enum { FLOW_TARGET, FLOW_TEXT, FLOW_MEMBER };

typedef struct {
  uint32_t target;
  unsigned char kind, role;
  /* The value was read by the name of this operation of a Map or Set, plus one. */
  unsigned char table;
} FlowFact;

typedef struct {
  FlowFact **entry, *storage;
} RegisterFlow;

static uint32_t call_target(const NativeCalls *calls, uint32_t id);
static uint32_t binding_target(const NativeCalls *calls, uint32_t module,
                               uint32_t slot);
static uint32_t member_target(const NativeCalls *calls, uint32_t text);
static int table_name(const NativeCalls *calls, uint32_t name);
static uint32_t capture_target(const NativeCalls *calls, const ZxFunction *f,
                               uint32_t capture);
static uint32_t local_target(const NativeCalls *calls, const ZxFunction *f,
                             uint32_t local);

/* A sum or difference of two words has magnitude below 2^33. This only
 * proves that fptosi to i64 is safe, not that the result is a word. */
static int word_sum(unsigned op, unsigned x, unsigned y) {
  return op <= 1 && x && y;
}

static RegFact flow_fact(FlowFact value) {
  unsigned char kind = value.kind;
  if (value.role) {
    return value.role == FLOW_TEXT
               ? (RegFact){.text = value.target}
               : (RegFact){.member = value.target, .table = value.table};
  }
  if (kind & FLOW_NUMBER) {
    return (RegFact){.known = 1,
                     .tag = ZX_NUMBER,
                     .fits_i64 = (kind & FLOW_FITS) == FLOW_FITS,
                     .word = kind >> FLOW_WORD_SHIFT,
                     .target = value.target};
  }
  if (kind == FLOW_BOOL) {
    return (RegFact){.known = 1, .tag = ZX_BOOLEAN, .target = value.target};
  }
  return (RegFact){.target = value.target, .table = value.table};
}

/* Classify successful results only. Dynamic operations still run, including
 * ToPrimitive, BigInt checks, throws and all reads through captured cells. */
static void flow_step(const ZxFunction *f, const ZxInstruction *op, FlowFact *state,
                      const NativeCalls *calls, const ZxFunction *home) {
  const uint32_t *a = op->args;
  unsigned char kind = 0, role = FLOW_TARGET, table = 0;
  uint32_t target = 0;
  switch (op->op) {
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
  case ZX_OP_THROW:
  case ZX_OP_LINE:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_LOCAL_SET:
  case ZX_OP_GLOBAL_SET:
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_SET:
    return;
  case ZX_OP_CLEAR:
    if (a[0] > f->registers || a[1] > f->registers - a[0]) {
      zx_error("bad native register range");
    }
    memset(state + a[0], 0, a[1] * sizeof *state);
    return;
  case ZX_OP_MOVE:
    kind = state[a[1]].kind;
    target = state[a[1]].target;
    role = state[a[1]].role;
    table = state[a[1]].table;
    break;
  case ZX_OP_STRING:
    role = FLOW_TEXT;
    target = a[1] + 1;
    break;
  case ZX_OP_GET:
  case ZX_OP_CALL:
    for (uint32_t i = 2; i < op->count && !target; i++) {
      if (a[i] < f->registers && state[a[i]].role == FLOW_TEXT) {
        target = member_target(calls, state[a[i]].target);
      }
    }
    role = target ? FLOW_MEMBER : FLOW_TARGET;
    if (calls && op->op == ZX_OP_GET && a[2] < f->registers &&
        state[a[2]].role == FLOW_TEXT) {
      table = (unsigned char)(table_name(calls, state[a[2]].target - 1) + 1);
    }
    break;
  case ZX_OP_CAPTURE_GET:
  case ZX_OP_LOCAL_GET:
    target = op->op == ZX_OP_LOCAL_GET ? local_target(calls, home, a[1])
                                       : capture_target(calls, home, a[1]);
    role = target ? FLOW_MEMBER : FLOW_TARGET;
    break;
  case ZX_OP_GLOBAL_GET:
    target = calls ? binding_target(calls, a[1], a[2]) : 0;
    break;
  case ZX_OP_CLOSURE:
    target = calls && op->count == 2 ? call_target(calls, a[1]) : 0;
    break;
  case ZX_OP_NUMBER: {
    unsigned word = fact_number_const(((uint64_t)a[2] << 32) | a[1]).word;
    kind = word ? FLOW_FITS | (word << FLOW_WORD_SHIFT) : FLOW_NUMBER;
    break;
  }
  case ZX_OP_BOOLEAN:
    kind = FLOW_BOOL;
    break;
  case ZX_OP_ARGUMENT:
    if (a[1] < f->arity) {
      unsigned tag = f->parameters[a[1]];
      kind = tag == ZX_NUMBER ? FLOW_NUMBER : tag == ZX_BOOLEAN ? FLOW_BOOL : 0;
    }
    break;
  case ZX_OP_I32_ARGUMENT:
    kind = FLOW_UNSIGNED;
    break;
  case ZX_OP_I32:
    kind = a[1] == ZX01_COMPARE                ? FLOW_BOOL
           : a[1] == ZX01_CONVERT && a[2] == 3 ? FLOW_SIGNED
                                               : FLOW_UNSIGNED;
    break;
  case ZX_OP_UNARY:
    if (!a[1]) {
      kind = FLOW_BOOL;
    } else if ((a[1] == 2 && op->count == 3) || (state[a[2]].kind & FLOW_NUMBER)) {
      kind = a[1] == 3 ? FLOW_SIGNED : FLOW_NUMBER;
    }
    break;
  case ZX_OP_ARITH: {
    unsigned x = state[a[2]].kind, y = state[a[3]].kind;
    int numbers = !!(x & y & FLOW_NUMBER);
    if (a[1] >= 6 && a[1] <= 11 && (op->count == 4 || a[1] <= 7 || numbers)) {
      kind = FLOW_BOOL;
    } else if (a[1] <= 5 && (x & y & FLOW_NUMBER)) {
      kind = word_sum(a[1], x >> FLOW_WORD_SHIFT, y >> FLOW_WORD_SHIFT) ? FLOW_FITS
                                                                        : FLOW_NUMBER;
    } else if (a[1] >= 12 && a[1] <= 17 &&
               (numbers || (op->count == 4 && ((x | y) & FLOW_NUMBER)))) {
      kind = a[1] == 17 ? FLOW_UNSIGNED : FLOW_SIGNED;
    }
    break;
  }
  default:
    /* The reader promotes private locals to MOVE. Loads of cells, globals
     * and properties are always unknown, even after a nearby store. */
    break;
  }
  if (op->count && a[0] < f->registers) {
    state[a[0]] =
        (FlowFact){.kind = kind, .target = target, .role = role, .table = table};
  }
}

/* F may be a copy with other registers. HOME is the program's own function, which
 * the guesses about its variables belong to. */
static RegisterFlow register_flow(const ZxFunction *f, const unsigned char *label,
                                  const NativeCalls *calls, const ZxFunction *home) {
  RegisterFlow flow = {0};
  size_t width = f->registers;
  size_t blocks = 1;
  for (uint32_t i = 1; i < f->length; ++i) {
    blocks += label[i];
  }
  /* Keep the existing eight-million-slot proof budget for generated graphs. */
  if (blocks == 1 || !width || width > (8u << 20) / blocks) {
    return flow;
  }
  flow.entry = calloc(f->length, sizeof *flow.entry);
  flow.storage = calloc(blocks * width, sizeof *flow.storage);
  FlowFact *state = malloc(width * sizeof *state);
  unsigned char *queued = calloc(f->length, 1);
  uint32_t *work = calloc(blocks, sizeof *work);
  if (!flow.entry || !flow.storage || !state || !queued || !work) {
    zx_error("out of memory");
  }
  /* NULL is unreachable. The first incoming edge initializes a block. Later
   * edges can only lose bits, so loops converge without trusting a backedge. */
  flow.entry[0] = flow.storage;
  FlowFact *next = flow.storage + width;
  size_t count = 1;
  work[0] = 0;
  while (count) {
    uint32_t pc = work[--count];
    queued[pc] = 0;
    memcpy(state, flow.entry[pc], width * sizeof *state);
    do {
      flow_step(f, f->code + pc++, state, calls, home);
    } while (pc < f->length && !label[pc]);
    const ZxInstruction *last = f->code + pc - 1;
    uint32_t successors[2];
    unsigned n = 0;
    if (last->op == ZX_OP_BRANCH || last->op == ZX_OP_JUMP) {
      successors[n++] = last->args[last->op == ZX_OP_BRANCH];
    }
    if (pc < f->length && last->op != ZX_OP_JUMP && last->op != ZX_OP_RETURN &&
        last->op != ZX_OP_THROW) {
      successors[n++] = pc;
    }
    for (unsigned j = 0; j < n; ++j) {
      uint32_t dest = successors[j];
      FlowFact *old = flow.entry[dest];
      int changed = !old;
      if (!old) {
        flow.entry[dest] = memcpy(next, state, width * sizeof *state);
        next += width;
      } else {
        for (size_t k = 0; k < width; ++k) {
          unsigned char kind = old[k].kind & state[k].kind;
          int same = old[k].target == state[k].target && old[k].role == state[k].role;
          uint32_t target = same ? old[k].target : 0;
          unsigned char role = target ? old[k].role : FLOW_TARGET;
          unsigned char table = old[k].table == state[k].table ? old[k].table : 0;
          changed |= old[k].kind != kind || old[k].target != target ||
                     old[k].role != role || old[k].table != table;
          old[k] =
              (FlowFact){.kind = kind, .target = target, .role = role, .table = table};
        }
      }
      if (changed && !queued[dest]) {
        work[count++] = dest;
        queued[dest] = 1;
      }
    }
  }
  free(work);
  free(queued);
  free(state);
  return flow;
}

static void store_number_const(const Emitter *e, uint32_t pc, uint32_t dst,
                               uint64_t bits) {
  address(e, pc, "d", dst);
  fprintf(e->out, "  store %%Value {i32 %u, double 0x%016" PRIX64 "}, ptr %%d%u\n",
          ZX_NUMBER, bits, pc);
}

static void copy_register(const Emitter *e, uint32_t pc, uint32_t dst, uint32_t src) {
  if (dst == src) {
    return;
  }
  address(e, pc, "a", src);
  address(e, pc, "d", dst);
  fprintf(e->out, "  call void @zx_value_copy(ptr %%d%u, ptr %%a%u)\n", pc, pc);
}

/* Use the same truncation interval as zx_to_uint32. Ordered comparisons
 * keep NaN, infinities and out-of-range doubles out of fptosi. */
static void word_range_guard(FILE *out, uint32_t pc, int check_x, int check_y) {
  if (check_x) {
    fprintf(out,
            "  %%xlo%u = fcmp oge double %%x%u, 0xC3E0000000000000\n"
            "  %%xhi%u = fcmp olt double %%x%u, 0x43E0000000000000\n"
            "  %%xfit%u = and i1 %%xlo%u, %%xhi%u\n",
            pc, pc, pc, pc, pc, pc, pc);
  }
  if (check_y) {
    fprintf(out,
            "  %%ylo%u = fcmp oge double %%y%u, 0xC3E0000000000000\n"
            "  %%yhi%u = fcmp olt double %%y%u, 0x43E0000000000000\n"
            "  %%yfit%u = and i1 %%ylo%u, %%yhi%u\n",
            pc, pc, pc, pc, pc, pc, pc);
  }
  if (check_x && check_y) {
    fprintf(out, "  %%fits%u = and i1 %%xfit%u, %%yfit%u\n", pc, pc, pc);
  }
  if (check_x || check_y) {
    fprintf(out, "  br i1 %%%s%u, label %%word%u, label %%dyn%u\nword%u:\n",
            (check_x && check_y) ? "fits"
            : check_x            ? "xfit"
                                 : "yfit",
            pc, pc, pc, pc);
  }
}

static void word_binary(FILE *out, uint32_t k, uint32_t pc, int a_const, uint32_t xw,
                        int a_ssa, uint32_t a_id, int b_const, uint32_t yw, int b_ssa,
                        uint32_t b_id) {
  static const char *const words[] = {"and", "or", "xor", "shl", "ashr", "lshr"};
  char left_ref[32], right_ref[32];
  if (a_const) {
    snprintf(left_ref, sizeof left_ref, "%" PRId64, zx_i32_signed(xw));
  } else if (a_ssa) {
    snprintf(left_ref, sizeof left_ref, "%%res%u", a_id);
  } else {
    fprintf(out, "  %%xw%u = call i32 @zx_ir_word(double %%x%u)\n", pc, pc);
    snprintf(left_ref, sizeof left_ref, "%%xw%u", pc);
  }
  if (b_const) {
    uint32_t rhs = k >= 15 ? (yw & 31u) : yw;
    snprintf(right_ref, sizeof right_ref, "%" PRId64, zx_i32_signed(rhs));
  } else if (b_ssa) {
    if (k >= 15) {
      fprintf(out, "  %%shift%u = and i32 %%res%u, 31\n", pc, b_id);
      snprintf(right_ref, sizeof right_ref, "%%shift%u", pc);
    } else {
      snprintf(right_ref, sizeof right_ref, "%%res%u", b_id);
    }
  } else {
    fprintf(out, "  %%yw%u = call i32 @zx_ir_word(double %%y%u)\n", pc, pc);
    if (k >= 15) {
      fprintf(out, "  %%shift%u = and i32 %%yw%u, 31\n", pc, pc);
      snprintf(right_ref, sizeof right_ref, "%%shift%u", pc);
    } else {
      snprintf(right_ref, sizeof right_ref, "%%yw%u", pc);
    }
  }
  fprintf(out,
          "  %%res%u = %s i32 %s, %s\n"
          "  %%v%u = %sitofp i32 %%res%u to double\n",
          pc, words[k - 12], left_ref, right_ref, pc, k == 17 ? "u" : "s", pc);
}

/* Tagged operations on non-numbers still have the language's coercion and
 * exception semantics. Only the proven numeric edge uses IEEE operations. */
static const char *const number_ops[] = {
    "fadd",     "fsub",     "fmul",     "fdiv",     "",         NULL,
    "fcmp oeq", "fcmp une", "fcmp olt", "fcmp ole", "fcmp ogt", "fcmp oge"};

static uint32_t append_try(const Emitter *e, uint32_t pc);
static void append_made(const Emitter *e, uint32_t group, uint32_t pc);
static int end_needs_fence(uint32_t k, const double *x, const double *y);

static void binary(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  uint32_t k = op->args[1];
  int word = op->op == ZX_OP_ARITH && k >= 12 && k <= 17;
  if (!word && (k >= sizeof number_ops / sizeof *number_ops || !number_ops[k])) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, op->args[0]);
    return;
  }
  uint32_t dst = op->args[0], left = op->args[2], right = op->args[3];
  RegFact fa = get_fact(e, left), fb = get_fact(e, right);
  uint32_t xw = 0, yw = 0;
  int a_const_word = word && fa.is_const && const_word(fa.bits, &xw);
  int b_const_word = word && fb.is_const && const_word(fb.bits, &yw);
  if (word && a_const_word && b_const_word) {
    uint32_t r = k == 12   ? (xw & yw)
                 : k == 13 ? (xw | yw)
                 : k == 14 ? (xw ^ yw)
                 : k == 15 ? (xw << (yw & 31u))
                 : k == 16 ? zx_i32_ashr(xw, yw)
                           : (xw >> (yw & 31u));
    double v = k == 17 ? (double)r : (double)zx_i32_signed(r);
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    store_number_const(e, pc, dst, bits);
    e->facts[dst] = fact_number_const(bits);
    return;
  }
  if (!word && (k <= 2 || k == 4) && fa.is_const && fb.is_const) {
    double x, y;
    memcpy(&x, &fa.bits, sizeof x);
    memcpy(&y, &fb.bits, sizeof y);
    /* A constant remainder needs neither libm nor an ARM division helper in
       the exported body. Keep exceptional operands on the runtime path. */
    if (isfinite(x) && isfinite(y) && (k != 4 || y != 0)) {
      double v = k == 0   ? x + y
                 : k == 1 ? x - y
                 : k == 2 ? x * y
                          : zx_number_remainder(x, y);
      if (isfinite(v)) {
        uint64_t bits;
        memcpy(&bits, &v, sizeof bits);
        store_number_const(e, pc, dst, bits);
        e->facts[dst] = fact_number_const(bits);
        return;
      }
    }
  }
  if (word) {
    if (k == 17 && b_const_word && (yw & 31u) == 0 && (fa.word & WORD_U32)) {
      copy_register(e, pc, dst, left);
      e->facts[dst] = fa;
      return;
    }
    if (k == 12 && b_const_word && yw == UINT32_MAX && (fa.word & WORD_I32)) {
      copy_register(e, pc, dst, left);
      e->facts[dst] = fa;
      return;
    }
    if (k == 12 && a_const_word && xw == UINT32_MAX && (fb.word & WORD_I32)) {
      copy_register(e, pc, dst, right);
      e->facts[dst] = fb;
      return;
    }
  }
  int a_num = fa.known && fa.tag == ZX_NUMBER;
  int b_num = fb.known && fb.tag == ZX_NUMBER;
  int a_ssa = word && !a_const_word && fa.has_i32;
  int b_ssa = word && !b_const_word && fb.has_i32;
  int need_tag = !a_num || !b_num;
  if (!a_const_word && !a_ssa) {
    address(e, pc, "a", left);
  }
  if (!b_const_word && !b_ssa) {
    address(e, pc, "b", right);
  }
  address(e, pc, "d", dst);
  if (need_tag) {
    if (!a_num) {
      fprintf(out,
              "  %%ta%u = load i32, ptr %%a%u\n  %%na%u = icmp eq i32 %%ta%u, %u\n", pc,
              pc, pc, pc, ZX_NUMBER);
    }
    if (!b_num) {
      fprintf(out,
              "  %%tb%u = load i32, ptr %%b%u\n  %%nb%u = icmp eq i32 %%tb%u, %u\n", pc,
              pc, pc, pc, ZX_NUMBER);
    }
    if (!a_num && !b_num) {
      fprintf(out, "  %%ok%u = and i1 %%na%u, %%nb%u\n", pc, pc, pc);
    }
    fprintf(out, "  br i1 %%%s%u, label %%num%u, label %%dyn%u\nnum%u:\n",
            (!a_num && !b_num) ? "ok"
            : !a_num           ? "na"
                               : "nb",
            pc, pc, pc, pc);
  }
  if (!a_const_word && !a_ssa) {
    fprintf(out,
            "  %%ax%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n  %%x%u = load "
            "double, ptr %%ax%u\n",
            pc, pc, pc, pc);
  }
  if (!b_const_word && !b_ssa) {
    fprintf(out,
            "  %%bx%u = getelementptr %%Value, ptr %%b%u, i32 0, i32 1\n  %%y%u = load "
            "double, ptr %%bx%u\n",
            pc, pc, pc, pc);
  }
  if (word) {
    word_binary(out, k, pc, a_const_word, xw, a_ssa, fa.i32_id, b_const_word, yw, b_ssa,
                fb.i32_id);
  } else if (k == 4) {
    fprintf(out, "  %%v%u = call double @zx_remainder(double %%x%u, double %%y%u)\n",
            pc, pc, pc);
  } else {
    double x, y;
    memcpy(&x, &fa.bits, sizeof x);
    memcpy(&y, &fb.bits, sizeof y);
    int fence = !(fa.word && fb.word) &&
                end_needs_fence(k, fa.is_const ? &x : NULL, fb.is_const ? &y : NULL);
    if (fence) {
      fprintf(out, "  %%end%u = call double @llvm.arithmetic.fence.f64(double %%y%u)\n",
              pc, pc);
    }
    fprintf(out, "  %%v%u = %s double %%x%u, %%%s%u\n", pc, number_ops[k], pc,
            fence ? "end" : "y", pc);
  }
  int comparison = !word && k >= 6;
  if (comparison) {
    fprintf(out, "  %%bool%u = uitofp i1 %%v%u to double\n", pc, pc);
  }
  /* These need no function of the language either; see zx_arith_direct. */
  int texts = !a_num && !b_num && comparison && op->op == ZX_OP_ARITH;
  fprintf(out,
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n  store i32 %u, "
          "ptr %%d%u\n  store double %%%s%u, ptr %%dx%u\n",
          pc, pc, comparison ? ZX_BOOLEAN : ZX_NUMBER, pc, comparison ? "bool" : "v",
          pc, pc);
  uint32_t append = 0;
  if (need_tag) {
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
    append = append_try(e, pc);
    if (texts) {
      e->uses_dense_slot = 1;
      fprintf(out,
              "  %%read%u = call i1 @zx_texts_compare(ptr %%a%u, ptr %%b%u, ptr %%d%u, "
              "i32 %u)\n"
              "  br i1 %%read%u, label %%join%u, label %%other%u\nother%u:\n",
              pc, pc, pc, pc, k, pc, pc, pc, pc);
    }
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, op);
    append_made(e, append, pc);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  int called = need_tag && op->count > 4; /* the function may return anything */
  if (comparison && (!called || k == 6 || k == 7)) {
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_BOOLEAN};
  } else if (called) {
    clear_fact(e, dst);
  } else if (word) {
    if (!need_tag || a_num || b_num) {
      unsigned char w = k == 17 ? (b_const_word && (yw & 31u) ? WORD_BOTH : WORD_U32)
                        : k == 12 && ((a_const_word && xw <= INT32_MAX) ||
                                      (b_const_word && yw <= INT32_MAX))
                            ? WORD_BOTH
                            : WORD_I32;
      e->facts[dst] = (RegFact){.known = 1,
                                .tag = ZX_NUMBER,
                                .word = w,
                                .has_i32 = (unsigned char)!need_tag,
                                .i32_id = pc};
    } else {
      clear_fact(e, dst);
    }
  } else if (!need_tag) {
    e->facts[dst] = (RegFact){
        .known = 1, .tag = ZX_NUMBER, .fits_i64 = word_sum(k, fa.word, fb.word)};
  } else {
    clear_fact(e, dst);
  }
}

static void unary_number(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  uint32_t dst = op->args[0], kind = op->args[1], src = op->args[2];
  RegFact fa = get_fact(e, src);
  uint32_t xw = 0;
  int c_word = kind == 3 && fa.is_const && const_word(fa.bits, &xw);
  if (c_word) {
    double v = (double)zx_i32_signed(~xw);
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    store_number_const(e, pc, dst, bits);
    e->facts[dst] = fact_number_const(bits);
    return;
  }
  if (kind == 1 && fa.is_const) {
    uint64_t bits = fa.bits ^ UINT64_C(0x8000000000000000);
    store_number_const(e, pc, dst, bits);
    e->facts[dst] = fact_number_const(bits);
    return;
  }
  if (kind == 2 && fa.known && fa.tag == ZX_NUMBER) {
    copy_register(e, pc, dst, src);
    e->facts[dst] = fa;
    return;
  }
  int a_num = fa.known && fa.tag == ZX_NUMBER;
  int a_ssa = kind == 3 && fa.has_i32;
  int need_dyn = !a_num;
  if (!a_ssa) {
    address(e, pc, "a", src);
  }
  address(e, pc, "d", dst);
  if (!a_num) {
    fprintf(
        out,
        "  %%ta%u = load i32, ptr %%a%u\n  %%na%u = icmp eq i32 %%ta%u, %u\n  br i1 "
        "%%na%u, label %%num%u, label %%dyn%u\nnum%u:\n",
        pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc);
  }
  if (!a_ssa) {
    fprintf(out,
            "  %%ax%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n  %%x%u = load "
            "double, ptr %%ax%u\n",
            pc, pc, pc, pc);
  }
  if (kind == 3) {
    if (a_ssa) {
      fprintf(out,
              "  %%res%u = xor i32 %%res%u, -1\n"
              "  %%v%u = sitofp i32 %%res%u to double\n",
              pc, fa.i32_id, pc, pc);
    } else {
      fprintf(out,
              "  %%xw%u = call i32 @zx_ir_word(double %%x%u)\n"
              "  %%res%u = xor i32 %%xw%u, -1\n"
              "  %%v%u = sitofp i32 %%res%u to double\n",
              pc, pc, pc, pc, pc, pc);
    }
  } else if (kind == 1) {
    fprintf(out, "  %%v%u = fneg double %%x%u\n", pc, pc);
  }
  fprintf(out,
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n  store i32 %u, "
          "ptr %%d%u\n  store double %%%s%u, ptr %%dx%u\n",
          pc, pc, ZX_NUMBER, pc, kind == 2 ? "x" : "v", pc, pc);
  if (need_dyn) {
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, op);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  if (!need_dyn) {
    e->facts[dst] = (RegFact){.known = 1,
                              .tag = ZX_NUMBER,
                              .word = kind == 3 ? WORD_I32 : WORD_NONE,
                              .has_i32 = (unsigned char)(kind == 3),
                              .i32_id = pc};
  } else {
    clear_fact(e, dst);
  }
}

/* Read the tag and any string metadata before writing the result, since
 * register allocation can reuse the argument slot. Keep the
 * builtin itself when another instruction can still observe its value. */
static void tag_query_call(Emitter *e, const ZxInstruction *builtin,
                           const ZxInstruction *call, uint32_t pc, int dead) {
  FILE *out = e->out;
  uint32_t dst = call->args[0], src = call->args[2];
  if (!dead) {
    flush_line(e);
    operation(e, builtin);
  }
  clear_fact(e, builtin->args[0]);
  /* A register move can prepare the argument without changing the callee.
     Keep the copy and its facts for later users, even if the result aliases
     the original source. */
  if (call != builtin + 1) {
    const uint32_t *move = builtin[1].args;
    copy_register(e, pc + 1, move[0], move[1]);
    e->facts[move[0]] = get_fact(e, move[1]);
  }
  address(e, pc, "a", src);
  address(e, pc, "d", dst);
  int tagged = builtin->args[1] != ZX_BUILTIN_VALUE_TYPE;
  if (tagged) {
    const char *kind =
        builtin->args[1] == ZX_BUILTIN_IS_BYTES ? "byte_string" : "closure";
    fprintf(out, "  %%res%u = call i32 @zx_%s_tag(ptr %%a%u)\n", pc, kind, pc);
  } else {
    fprintf(out, "  %%res%u = load i32, ptr %%a%u\n", pc, pc);
  }
  fprintf(out,
          "  %%kind%u = sitofp i32 %%res%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %%kind%u, ptr %%dx%u\n",
          pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  e->facts[dst] = (RegFact){.known = 1,
                            .tag = ZX_NUMBER,
                            .word = tagged ? WORD_BOTH : WORD_I32,
                            .has_i32 = 1,
                            .i32_id = pc};
}

/* Ask a closure for its declared result without a runtime call frame. A likely
   callee answers from its own identity. */
static void result_type_query(Emitter *e, const ZxInstruction *builtin,
                              const ZxInstruction *call, uint32_t pc, int dead) {
  uint32_t dst = call->args[0], member = get_fact(e, call->args[2]).member;
  FILE *out = e->out;
  if (!dead) {
    flush_line(e);
    operation(e, builtin);
  }
  clear_fact(e, builtin->args[0]);
  address(e, pc, "a", call->args[2]);
  address(e, pc, "d", dst);
  if (member) {
    char text[64];
    const char *runtime = runtime_operand(out, e->calls, member - 1, pc * 3, text);
    fprintf(out,
            "  br label %%from%u\nfrom%u:\n"
            "  %%same%u = call i32 @zx_closure_runs(ptr %%a%u, i32 %s)\n"
            "  %%likely%u = icmp ne i32 %%same%u, 0\n"
            "  br i1 %%likely%u, label %%typed%u, label %%ask%u, !prof !8\nask%u:\n",
            pc, pc, pc, pc, runtime, pc, pc, pc, pc, pc, pc);
  }
  fprintf(out, "  %%%s%u = call i32 @zx_ir_result_type(ptr %%ctx, ptr %%a%u)\n",
          member ? "asked" : "res", pc, pc);
  if (member) {
    fprintf(out,
            "  br label %%typed%u\ntyped%u:\n"
            "  %%res%u = phi i32 [%%asked%u, %%ask%u], [%u, %%from%u]\n",
            pc, pc, pc, pc, pc, e->calls->program->functions[member - 1].result, pc);
  }
  fprintf(out,
          "  %%kind%u = sitofp i32 %%res%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %%kind%u, ptr %%dx%u\n",
          pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  e->facts[dst] = (RegFact){
      .known = 1, .tag = ZX_NUMBER, .word = WORD_BOTH, .has_i32 = 1, .i32_id = pc};
}

static int guarded_call(Emitter *e, const ZxInstruction *op, uint32_t target,
                        uint32_t any_closure);
static int table_apply_call(Emitter *e, const ZxInstruction *op, uint32_t pc);

/* A call whose callee is not proven. Pass the arguments in order, so the
   runtime does not decode the operands a second time. */
static void dynamic_call(Emitter *e, const ZxInstruction *op) {
  if (e->storage_path) {
    operation(e, op);
    return;
  }
  if (e->byte_store) {
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  uint32_t member = get_fact(e, op->args[1]).member;
  if (!member || !guarded_call(e, op, member - 1, 1)) {
    shared_call(e, op, "zx_shared_call_value");
    fputs(")\n", e->out);
  }
}

/* A method whose object is known before its arguments collects them in an array
 * and calls through CALL_THIS. When nothing else reads that array, let one shared
 * helper make the call without it. */
static int method_call(Emitter *e, const ZxInstruction *op, uint32_t pc,
                       const unsigned char *label) {
  const ZxFunction *f = e->f;
  if (e->storage_path || op->op != ZX_OP_ARRAY || !op->count || pc + 2 >= f->length ||
      label[pc + 1] || label[pc + 2]) {
    return 0;
  }
  const ZxInstruction *apply = op + 1, *call = op + 2;
  if (apply->op != ZX_OP_BUILTIN || apply->args[1] != ZX_BUILTIN_CALL_THIS ||
      call->op != ZX_OP_CALL || call->count != 5 || call->args[1] != apply->args[0] ||
      call->args[4] != op->args[0] || call->args[2] == op->args[0] ||
      call->args[3] == op->args[0] || call->args[2] == apply->args[0] ||
      call->args[3] == apply->args[0] || op->args[0] == apply->args[0] ||
      (call->args[0] != op->args[0] && !register_dead_after(f, pc + 3, op->args[0])) ||
      (call->args[0] != apply->args[0] &&
       !register_dead_after(f, pc + 3, apply->args[0]))) {
    return 0;
  }
  uint32_t count = op->count + apply->count + call->count;
  uint32_t *words = malloc(count * sizeof *words);
  if (!words) {
    zx_error("out of memory");
  }
  uint32_t *next = words;
  for (uint32_t i = 0; i < 3; i++) {
    memcpy(next, op[i].args, op[i].count * sizeof *words);
    next += op[i].count;
  }
  for (uint32_t i = 0; e->pending && i < count; i++) {
    /* The builtin number is not a register, which at worst keeps the steps apart. */
    if (words[i] < f->registers && e->pending[words[i]]) {
      free(words);
      return 0;
    }
  }
  if (e->byte_store) {
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  int table = table_apply_call(e, op, pc);
  if (!table) {
    flush_line(e);
  }
  next = words;
  for (uint32_t i = 0; i < 3; i++) {
    memcpy(next, frame_operands(e, op + i)->args, op[i].count * sizeof *words);
    next += op[i].count;
  }
  ZxInstruction all = {.op = ZX_OP_JUMP, .args = words, .count = count};
  shared_call(e, &all, "zx_shared_call_method");
  fputs(")\n", e->out);
  if (table) {
    fprintf(e->out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  free(words);
  clear_fact(e, op->args[0]);
  clear_fact(e, apply->args[0]);
  clear_fact(e, call->args[0]);
  return 1;
}

/* Leave a constant to the call that reads it. */
static int defer_load(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  if (!e->reader || !e->reader[pc]) {
    return 0;
  }
  const uint32_t *a = op->args;
  clear_fact(e, a[0]);
  if (op->op == ZX_OP_STRING) {
    e->facts[a[0]].text = a[1] + 1;
  } else if (op->op == ZX_OP_GLOBAL_GET) {
    e->facts[a[0]].target = e->calls ? binding_target(e->calls, a[1], a[2]) : 0;
  } else {
    e->facts[a[0]] = fact_number_const(((uint64_t)a[2] << 32) | a[1]);
  }
  e->pending[a[0]] = pc + 1;
  return 1;
}

static void literal(Emitter *e, const ZxInstruction *op, uint32_t i);
static int direct_body_target(const NativeCalls *calls, uint32_t id);

/* Finish a call with constants left to it. Without a shared helper, load them
 * now and report the call as still to be written. */
static int deferred_call(Emitter *e, const ZxInstruction *op, uint32_t member) {
  if (!e->pending || op->op != ZX_OP_CALL) {
    return 0;
  }
  const uint32_t *a = op->args;
  uint32_t left = 0;
  for (uint32_t k = 1; k < op->count; k++) {
    left |= e->pending[a[k]];
  }
  if (!left) {
    return 0;
  }
  RegFact callee = get_fact(e, a[1]);
  uint32_t target = callee.target;
  if (target && direct_body_target(e->calls, target - 1)) {
    int result = e->calls->program->functions[target - 1].result;
    if (e->calls->scalar[target - 1] || result == ZX_RESULT_ASYNC ||
        result == ZX_RESULT_PACK) {
      target = 0;
    }
  } else {
    target = 0;
  }
  flush_line(e);
  if (e->byte_store) {
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  if (target                            ? guarded_call(e, op, target - 1, 0)
      : callee.member && !callee.target ? guarded_call(e, op, callee.member - 1, 1)
                                        : 0) {
    clear_fact(e, a[0]);
    e->facts[a[0]].member = member;
    return 1;
  }
  for (uint32_t k = 1; k < op->count; k++) {
    uint32_t load = e->pending[a[k]];
    if (load) {
      const ZxInstruction *def = e->f->code + load - 1;
      e->pending[a[k]] = 0;
      if (def->op == ZX_OP_NUMBER) {
        literal(e, def, load - 1);
      } else if (!context_read(e, def, load - 1)) {
        operation(e, def);
      }
    }
  }
  return 0;
}

/* Round a numeric argument exactly once. Preserve the original call for
 * coercions, including user code, and materialize a live builtin register. */
static void fround_call(Emitter *e, const ZxInstruction *builtin,
                        const ZxInstruction *call, uint32_t pc, int dead) {
  FILE *out = e->out;
  uint32_t dst = call->args[0], src = call->args[2];
  RegFact input = get_fact(e, src);
  int guard = !input.known || input.tag != ZX_NUMBER;
  if (!dead) {
    flush_line(e);
    operation(e, builtin);
  }
  clear_fact(e, builtin->args[0]);
  address(e, pc, "a", src);
  if (guard) {
    fprintf(out,
            "  %%ta%u = load i32, ptr %%a%u\n"
            "  %%na%u = icmp eq i32 %%ta%u, %u\n"
            "  br i1 %%na%u, label %%num%u, label %%dyn%u\nnum%u:\n",
            pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc);
  }
  address(e, pc, "d", dst);
  fprintf(out,
          "  %%ax%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
          "  %%x%u = load double, ptr %%ax%u\n"
          "  %%f%u = fptrunc double %%x%u to float\n"
          "  %%v%u = fpext float %%f%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %%v%u, ptr %%dx%u\n",
          pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  if (guard) {
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    if (dead) {
      slow_operation(e, builtin);
    }
    slow_operation(e, call);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER};
}

/* SAME_VALUE returns a numeric zero or one. Read both operands before
   writing an aliased destination. Only a long, distinct string pair of
   equal length needs the runtime comparison and its source location. */
static void same_value_call(Emitter *e, const ZxInstruction *builtin,
                            const ZxInstruction *call, uint32_t pc, int dead) {
  FILE *out = e->out;
  uint32_t dst = call->args[0];
  if (!dead) {
    flush_line(e);
    operation(e, builtin);
  }
  clear_fact(e, builtin->args[0]);
  if (call != builtin + 1) {
    const uint32_t *move = builtin[1].args;
    copy_register(e, pc + 1, move[0], move[1]);
    e->facts[move[0]] = get_fact(e, move[1]);
  }
  address(e, pc, "a", call->args[2]);
  address(e, pc, "b", call->args[3]);
  address(e, pc, "d", dst);
  fprintf(out,
          "  %%same%u = call i32 @zx_same_tagged(ptr %%a%u, ptr %%b%u)\n"
          "  %%content%u = icmp eq i32 %%same%u, -1\n"
          "  br i1 %%content%u, label %%text%u, label %%tagged%u\n"
          "text%u:\n",
          pc, pc, pc, pc, pc, pc, pc, pc, pc);
  if (e->storage_path) {
    fprintf(out, "  br label %%reject\ntagged%u:\n  %%res%u = add i32 %%same%u, 0\n",
            pc, pc, pc);
  } else {
    if (dead) {
      if (e->line) {
        emit_line_call(e);
      }
      slow_operation(e, builtin);
    }
    slow_operation(e, call);
    fprintf(out,
            "  %%tp%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  %%tv%u = load double, ptr %%tp%u\n"
            "  %%teq%u = fptoui double %%tv%u to i32\n"
            "  br label %%done%u\ntagged%u:\n"
            "  br label %%done%u\ndone%u:\n"
            "  %%res%u = phi i32 [ %%same%u, %%tagged%u ], [ %%teq%u, %%text%u ]\n",
            pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc);
  }
  fprintf(out,
          "  %%n%u = uitofp i32 %%res%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store double %%n%u, ptr %%dx%u\n",
          pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  e->facts[dst] = (RegFact){
      .known = 1, .tag = ZX_NUMBER, .word = WORD_BOTH, .has_i32 = 1, .i32_id = pc};
}

static void imul_call(Emitter *e, const ZxInstruction *builtin,
                      const ZxInstruction *call, uint32_t pc) {
  FILE *out = e->out;
  uint32_t dst = call->args[0], left = call->args[2], right = call->args[3];
  RegFact fa = get_fact(e, left), fb = get_fact(e, right);
  uint32_t xw = 0, yw = 0;
  int a_const = fa.is_const && const_word(fa.bits, &xw);
  int b_const = fb.is_const && const_word(fb.bits, &yw);
  if (a_const && b_const) {
    double v = (double)zx_i32_signed(xw * yw);
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    store_number_const(e, pc, dst, bits);
    e->facts[dst] = fact_number_const(bits);
    return;
  }
  int a_num = fa.known && fa.tag == ZX_NUMBER;
  int b_num = fb.known && fb.tag == ZX_NUMBER;
  int a_ssa = !a_const && fa.has_i32;
  int b_ssa = !b_const && fb.has_i32;
  int check_x = !a_const && !a_ssa && !fa.word && !fa.fits_i64;
  int check_y = !b_const && !b_ssa && !fb.word && !fb.fits_i64;
  int need_tag = !a_num || !b_num;
  int need_dyn = need_tag || check_x || check_y;
  if (!a_const && !a_ssa) {
    address(e, pc, "a", left);
  }
  if (!b_const && !b_ssa) {
    address(e, pc, "b", right);
  }
  address(e, pc, "d", dst);
  if (need_tag) {
    if (!a_num) {
      fprintf(out,
              "  %%ta%u = load i32, ptr %%a%u\n  %%na%u = icmp eq i32 %%ta%u, %u\n", pc,
              pc, pc, pc, ZX_NUMBER);
    }
    if (!b_num) {
      fprintf(out,
              "  %%tb%u = load i32, ptr %%b%u\n  %%nb%u = icmp eq i32 %%tb%u, %u\n", pc,
              pc, pc, pc, ZX_NUMBER);
    }
    if (!a_num && !b_num) {
      fprintf(out, "  %%ok%u = and i1 %%na%u, %%nb%u\n", pc, pc, pc);
    }
    fprintf(out, "  br i1 %%%s%u, label %%num%u, label %%dyn%u\nnum%u:\n",
            (!a_num && !b_num) ? "ok"
            : !a_num           ? "na"
                               : "nb",
            pc, pc, pc, pc);
  }
  if (!a_const && !a_ssa) {
    fprintf(out,
            "  %%ax%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n  %%x%u = load "
            "double, ptr %%ax%u\n",
            pc, pc, pc, pc);
  }
  if (!b_const && !b_ssa) {
    fprintf(out,
            "  %%bx%u = getelementptr %%Value, ptr %%b%u, i32 0, i32 1\n  %%y%u = load "
            "double, ptr %%bx%u\n",
            pc, pc, pc, pc);
  }
  word_range_guard(out, pc, check_x, check_y);
  char left_ref[32], right_ref[32];
  if (a_const) {
    snprintf(left_ref, sizeof left_ref, "%" PRId64, zx_i32_signed(xw));
  } else if (a_ssa) {
    snprintf(left_ref, sizeof left_ref, "%%res%u", fa.i32_id);
  } else {
    fprintf(
        out,
        "  %%xi%u = fptosi double %%x%u to i64\n  %%xw%u = trunc i64 %%xi%u to i32\n",
        pc, pc, pc, pc);
    snprintf(left_ref, sizeof left_ref, "%%xw%u", pc);
  }
  if (b_const) {
    snprintf(right_ref, sizeof right_ref, "%" PRId64, zx_i32_signed(yw));
  } else if (b_ssa) {
    snprintf(right_ref, sizeof right_ref, "%%res%u", fb.i32_id);
  } else {
    fprintf(
        out,
        "  %%yi%u = fptosi double %%y%u to i64\n  %%yw%u = trunc i64 %%yi%u to i32\n",
        pc, pc, pc, pc);
    snprintf(right_ref, sizeof right_ref, "%%yw%u", pc);
  }
  fprintf(out,
          "  %%res%u = mul i32 %s, %s\n  %%v%u = sitofp i32 %%res%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n  store i32 %u, "
          "ptr %%d%u\n  store double %%v%u, ptr %%dx%u\n",
          pc, left_ref, right_ref, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  if (need_dyn) {
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, builtin);
    slow_operation(e, call);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  e->facts[dst] = (RegFact){.known = 1,
                            .tag = ZX_NUMBER,
                            .word = WORD_I32,
                            .has_i32 = (unsigned char)!need_dyn,
                            .i32_id = pc};
}

static void i32_load_operand(Emitter *e, uint32_t pc, char side, uint32_t reg,
                             char out_ref[32]) {
  RegFact f = get_fact(e, reg);
  uint32_t w = 0;
  if (f.is_const && const_word(f.bits, &w)) {
    snprintf(out_ref, 32, "%" PRId64, zx_i32_signed(w));
    return;
  }
  if (f.has_i32) {
    snprintf(out_ref, 32, "%%res%u", f.i32_id);
    return;
  }
  char aname[4] = {side, 0};
  address(e, pc, aname, reg);
  fprintf(e->out,
          "  %%%cp%u = getelementptr %%Value, ptr %%%c%u, i32 0, i32 1\n"
          "  %%%cd%u = load double, ptr %%%cp%u\n"
          "  %%%cw%u = fptoui double %%%cd%u to i32\n",
          side, pc, side, pc, side, pc, side, pc, side, pc, side, pc);
  snprintf(out_ref, 32, "%%%cw%u", side, pc);
}

static const char *typed_convert_ir(uint32_t type) {
  switch (type) {
  case ZX01_I32:
    return "i32";
  case ZX01_I64:
    return "i64";
  case ZX01_F32:
    return "float";
  case ZX01_F64:
    return "double";
  default:
    return NULL;
  }
}

/* The conversions the verifier admits, with the selector 9 bit casts. */
static int typed_convert_valid(uint32_t mode, uint32_t from, uint32_t to) {
  int from_float = from == ZX01_F32 || from == ZX01_F64;
  int to_float = to == ZX01_F32 || to == ZX01_F64;
  switch (mode) {
  case 0:
    return from == ZX01_I64 && to == ZX01_I32;
  case 1:
  case 2:
    return from == ZX01_I32 && to == ZX01_I64;
  case 3:
  case 4:
    return !from_float && typed_convert_ir(from) && to_float;
  case 5:
  case 6:
    return from_float && !to_float && typed_convert_ir(to);
  case 7:
    return from == ZX01_F32 && to == ZX01_F64;
  case 8:
    return from == ZX01_F64 && to == ZX01_F32;
  case 9:
    return (from == ZX01_I32 && to == ZX01_F32) ||
           (from == ZX01_F32 && to == ZX01_I32) ||
           (from == ZX01_I64 && to == ZX01_F64) || (from == ZX01_F64 && to == ZX01_I64);
  case 10:
    return from_float && to == ZX01_I32;
  default:
    return 0;
  }
}

/* Lower a verified TYPED_CONVERT to native LLVM conversions, as typed.h
   defines them on frame registers: an i32 is its unsigned pattern in a Number,
   f32 and f64 are Numbers and an i64 is a word. Out-of-range float-to-integer
   conversions defer to zx_op_TYPED_CONVERT, which reports the error. */
static void typed_convert_op(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  const uint32_t *a = op->args;
  uint32_t dst = a[0], mode = a[1], from = a[2], to = a[3];
  if (!typed_convert_valid(mode, from, to)) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, dst);
    return;
  }
  /* A signed word already held in SSA, including a value tag, survives
     a signed double-to-i32 conversion exactly, and every word survives the
     modulo one. Store its unsigned pattern. */
  RegFact input = get_fact(e, a[4]);
  if (from == ZX01_F64 && to == ZX01_I32 && input.has_i32 &&
      ((mode == 5 && (input.word & WORD_I32)) ||
       (mode == 10 && (input.word & (WORD_I32 | WORD_U32))))) {
    address(e, pc, "d", dst);
    fprintf(out,
            "  %%n%u = uitofp i32 %%res%u to double\n"
            "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  store i32 %u, ptr %%d%u\n  store double %%n%u, ptr %%dx%u\n",
            pc, input.i32_id, pc, pc, ZX_NUMBER, pc, pc, pc);
    input.word = WORD_U32;
    e->facts[dst] = input;
    return;
  }
  const char *result = typed_convert_ir(to);
  address(e, pc, "a", a[4]);
  fprintf(out, "  %%ap%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n", pc, pc);
  if (from == ZX01_I64) {
    fprintf(out, "  %%x%u = load i64, ptr %%ap%u\n", pc, pc);
  } else {
    fprintf(out, "  %%xd%u = load double, ptr %%ap%u\n", pc, pc);
    if (from == ZX01_I32) {
      fprintf(out, "  %%x%u = fptoui double %%xd%u to i32\n", pc, pc);
    } else if (from == ZX01_F32 && mode == 9) {
      fprintf(out, "  %%x%u = fptrunc double %%xd%u to float\n", pc, pc);
    }
  }
  /* Float sources other than bit casts read the Number itself. */
  int float_source = from == ZX01_F32 || from == ZX01_F64;
  char x[24];
  if (float_source && !(from == ZX01_F32 && mode == 9)) {
    snprintf(x, sizeof x, "%%xd%u", pc);
  } else {
    snprintf(x, sizeof x, "%%x%u", pc);
  }
  int guarded = mode == 5 || mode == 6;
  switch (mode) {
  case 0:
    fprintf(out, "  %%r%u = trunc i64 %s to i32\n", pc, x);
    break;
  case 1:
  case 2:
    fprintf(out, "  %%r%u = %cext i32 %s to i64\n", pc, mode == 1 ? 's' : 'z', x);
    break;
  case 3:
  case 4:
    fprintf(out, "  %%r%u = %citofp %s %s to %s\n", pc, mode == 3 ? 's' : 'u',
            typed_convert_ir(from), x, result);
    break;
  case 5:
  case 6: {
    int wide = to == ZX01_I64;
    /* trunc(x) lies in the target range exactly when x lies strictly inside
       the neighbouring integers, both representable; at -2^63 no double lies
       between them. fpto[su]i rounds toward zero, and NaN fails both checks. */
    const char *above = mode == 5 && wide ? "oge" : "ogt";
    const char *lo = mode == 6 ? "0xBFF0000000000000"
                     : wide    ? "0xC3E0000000000000"
                               : "0xC1E0000000200000";
    const char *hi = mode == 5 ? (wide ? "0x43E0000000000000" : "0x41E0000000000000")
                               : (wide ? "0x43F0000000000000" : "0x41F0000000000000");
    fprintf(out,
            "  %%lo%u = fcmp %s double %s, %s\n"
            "  %%hi%u = fcmp olt double %s, %s\n"
            "  %%ok%u = and i1 %%lo%u, %%hi%u\n"
            "  br i1 %%ok%u, label %%hit%u, label %%dyn%u\nhit%u:\n"
            "  %%r%u = fpto%ci double %s to %s\n",
            pc, above, x, lo, pc, x, hi, pc, pc, pc, pc, pc, pc, pc, pc,
            mode == 5 ? 's' : 'u', x, result);
    break;
  }
  case 7:
    break;
  case 8:
    fprintf(out, "  %%r%u = fptrunc double %s to float\n", pc, x);
    break;
  case 10:
    fprintf(out, "  %%r%u = call i32 @zx_ir_word(double %s)\n", pc, x);
    break;
  default:
    fprintf(out, "  %%r%u = bitcast %s %s to %s\n", pc, typed_convert_ir(from), x,
            result);
    break;
  }
  /* Widening keeps the Number; every other mode produced %r. */
  char value[24];
  if (mode == 7) {
    snprintf(value, sizeof value, "%s", x);
  } else {
    snprintf(value, sizeof value, "%%r%u", pc);
  }
  address(e, pc, "d", dst);
  fprintf(out, "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n", pc, pc);
  if (to == ZX01_I64) {
    fprintf(out,
            "  store i32 %d, ptr %%d%u\n"
            "  store i64 %s, ptr %%dx%u\n",
            ZX_WORD, pc, value, pc);
  } else {
    char number[24];
    snprintf(number, sizeof number, "%%n%u", pc);
    if (to == ZX01_I32) {
      fprintf(out, "  %%n%u = uitofp i32 %s to double\n", pc, value);
    } else if (to == ZX01_F32) {
      fprintf(out, "  %%n%u = fpext float %s to double\n", pc, value);
    } else {
      snprintf(number, sizeof number, "%s", value);
    }
    fprintf(out,
            "  store i32 %u, ptr %%d%u\n"
            "  store double %s, ptr %%dx%u\n",
            ZX_NUMBER, pc, number, pc);
  }
  if (guarded) {
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, op);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  if (to == ZX01_I64) {
    clear_fact(e, dst);
  } else {
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER};
  }
}

static const char *float_function(uint32_t op) {
  return op == ZX01_FLOOR  ? "zx_floor"
         : op == ZX01_CEIL ? "zx_ceil"
         : op == ZX01_SQRT ? "llvm.sqrt"
                           : "zx_trunc";
}

/* Emit the total typed operations on f64 and i64 in place. The verified graph
 * proves both operands. The runtime does the rest and reports their errors. */
static void typed_arithmetic(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  const uint32_t *a = op->args;
  int root = a[1] == ZX01_F64 && ZX01_FLOAT_UNARY(a[2]);
  const char *name = a[1] != ZX01_I64    ? NULL
                     : a[2] == ZX01_ADD  ? "add"
                     : a[2] == ZX01_SUB  ? "sub"
                     : a[2] == ZX01_MUL  ? "mul"
                     : a[2] == ZX01_BAND ? "and"
                     : a[2] == ZX01_BOR  ? "or"
                     : a[2] == ZX01_XOR  ? "xor"
                                         : NULL;
  if (!root && !name) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, a[0]);
    return;
  }
  const char *type = root ? "double" : "i64";
  address(e, pc, "a", a[3]);
  fprintf(out,
          "  %%ap%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
          "  %%x%u = load %s, ptr %%ap%u\n",
          pc, pc, pc, type, pc);
  if (root) {
    fprintf(out, "  %%r%u = call double @%s.f64(double %%x%u)\n", pc,
            float_function(a[2]), pc);
  } else {
    address(e, pc, "b", a[4]);
    fprintf(out,
            "  %%bp%u = getelementptr %%Value, ptr %%b%u, i32 0, i32 1\n"
            "  %%y%u = load i64, ptr %%bp%u\n"
            "  %%r%u = %s i64 %%x%u, %%y%u\n",
            pc, pc, pc, pc, pc, name, pc, pc);
  }
  address(e, pc, "d", a[0]);
  fprintf(out,
          "  %%dp%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store %s %%r%u, ptr %%dp%u\n",
          pc, pc, root ? ZX_NUMBER : ZX_WORD, pc, type, pc, pc);
  clear_fact(e, a[0]);
  if (root) {
    e->facts[a[0]] = (RegFact){.known = 1, .tag = ZX_NUMBER};
  }
}

/* The host address a C address in a register names, as pointer %q. Memory that
 * the program does not own faults, and the runtime reports that. */
static void memory_pointer(Emitter *e, uint32_t reg, uint32_t pc) {
  FILE *out = e->out;
  address(e, pc, "a", reg);
  /* The memory descriptor belongs to the invocation. Its backing store can
     move during a call, so always load the current base from the descriptor. */
  if (!e->memory_pc) {
    fprintf(out, "  %%mem%u = call ptr @zx_ir_typed_memory(ptr %%ctx)\n", pc);
    e->memory_pc = pc + 1;
  }
  fprintf(out,
          "  %%ap%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
          "  %%an%u = load double, ptr %%ap%u\n"
          "  %%at%u = fptoui double %%an%u to i32\n"
          "  %%wide%u = zext i32 %%at%u to i64\n"
          "  %%origin%u = load ptr, ptr %%mem%u\n"
          "  %%q%u = getelementptr i8, ptr %%origin%u, i64 %%wide%u\n",
          pc, pc, pc, pc, pc, pc, pc, pc, pc, e->memory_pc - 1, pc, pc, pc);
}

/* Read C memory in place. Words are held as unsigned Numbers. */
static void memory_load(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  static const char *const stored[] = {"i8",  "i8",    "i16",    "i16", "i32",
                                       "i64", "float", "double", "i32"};
  FILE *out = e->out;
  uint32_t kind = op->args[1];
  memory_pointer(e, op->args[2], pc);
  fprintf(out, "  %%r%u = load %s, ptr %%q%u, align 1\n", pc, stored[kind], pc);
  if (kind == ZX_LOAD_S8 || kind == ZX_LOAD_S16) {
    fprintf(out,
            "  %%w%u = sext %s %%r%u to i32\n"
            "  %%n%u = uitofp i32 %%w%u to double\n",
            pc, stored[kind], pc, pc, pc);
  } else if (kind == ZX_LOAD_F32) {
    fprintf(out, "  %%n%u = fpext float %%r%u to double\n", pc, pc);
  } else if (kind != ZX_LOAD_I64 && kind != ZX_LOAD_F64) {
    fprintf(out, "  %%n%u = uitofp %s %%r%u to double\n", pc, stored[kind], pc);
  }
  address(e, pc, "d", op->args[0]);
  fprintf(out,
          "  %%dp%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n  store %s %%%c%u, ptr %%dp%u\n",
          pc, pc, kind == ZX_LOAD_I64 ? ZX_WORD : ZX_NUMBER, pc,
          kind == ZX_LOAD_I64 ? "i64" : "double",
          kind == ZX_LOAD_I64 || kind == ZX_LOAD_F64 ? 'r' : 'n', pc, pc);
  clear_fact(e, op->args[0]);
  if (kind != ZX_LOAD_I64) {
    e->facts[op->args[0]] = (RegFact){.known = 1, .tag = ZX_NUMBER};
  }
}

/* Write C memory in place. A pointer fills eight bytes. */
static void memory_store(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  static const char *const stored[] = {"i8",    "i16",    "i32", "i64",
                                       "float", "double", "i64"};
  FILE *out = e->out;
  uint32_t kind = op->args[0];
  memory_pointer(e, op->args[1], pc);
  address(e, pc, "b", op->args[2]);
  fprintf(out,
          "  %%bp%u = getelementptr %%Value, ptr %%b%u, i32 0, i32 1\n"
          "  %%x%u = load %s, ptr %%bp%u\n",
          pc, pc, pc, kind == ZX_STORE_I64 ? "i64" : "double", pc);
  if (kind == ZX_STORE_F32) {
    fprintf(out, "  %%r%u = fptrunc double %%x%u to float\n", pc, pc);
  } else if (kind != ZX_STORE_I64 && kind != ZX_STORE_F64) {
    fprintf(out, "  %%w%u = fptoui double %%x%u to i32\n", pc, pc);
    if (kind != ZX_STORE_I32) {
      fprintf(out, "  %%r%u = %s i32 %%w%u to %s\n", pc,
              kind == ZX_STORE_POINTER ? "zext" : "trunc", pc, stored[kind]);
    }
  }
  fprintf(out, "  store %s %%%c%u, ptr %%q%u, align 1\n", stored[kind],
          kind == ZX_STORE_I64 || kind == ZX_STORE_F64 ? 'x'
          : kind == ZX_STORE_I32                       ? 'w'
                                                       : 'r',
          pc, pc);
}

/* A boolean condition selects its operand register directly; any other
   condition keeps zx_op_TYPED_SELECT and its general truth test. */
static void typed_select_op(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  const uint32_t *a = op->args;
  RegFact condition = get_fact(e, a[1]);
  int checked = !(condition.known && condition.tag == ZX_BOOLEAN);
  address(e, pc, "sc", a[1]);
  if (checked) {
    fprintf(out,
            "  %%sct%u = load i32, ptr %%sc%u\n"
            "  %%scb%u = icmp eq i32 %%sct%u, %u\n"
            "  br i1 %%scb%u, label %%sfast%u, label %%sslow%u\nsfast%u:\n",
            pc, pc, pc, pc, ZX_BOOLEAN, pc, pc, pc, pc);
  }
  address(e, pc, "st", a[2]);
  address(e, pc, "sf", a[3]);
  address(e, pc, "sd", a[0]);
  fprintf(out,
          "  %%scp%u = getelementptr %%Value, ptr %%sc%u, i32 0, i32 1\n"
          "  %%scx%u = load double, ptr %%scp%u\n"
          "  %%scz%u = fcmp une double %%scx%u, 0.0\n"
          "  %%ss%u = select i1 %%scz%u, ptr %%st%u, ptr %%sf%u\n"
          "  call void @zx_value_copy(ptr %%sd%u, ptr %%ss%u)\n",
          pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc);
  if (checked) {
    fprintf(out, "  br label %%sjoin%u\nsslow%u:\n", pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    operation(e, op);
    fprintf(out, "  br label %%sjoin%u\nsjoin%u:\n", pc, pc);
  }
  clear_fact(e, a[0]);
}

/* Lower verified ZX01 i32 instructions directly to native LLVM i32.
   All verified i32 operands carry exact unsigned 32-bit patterns in Number slots.
   Trapping divisions and out-of-range float conversions defer to zx_op_I32. */
static void i32_op(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  uint32_t dst = op->args[0], kind = op->args[1], mode = op->args[2];
  uint32_t left = op->args[3], right = op->args[4];
  if (kind == ZX01_CONVERT) {
    if (mode == 3 || mode == 4) {
      char lhs[32];
      i32_load_operand(e, pc, 'a', left, lhs);
      address(e, pc, "d", dst);
      fprintf(out,
              "  %%res%u = add i32 %s, 0\n"
              "  %%v%u = %sitofp i32 %%res%u to double\n"
              "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
              "  store i32 %u, ptr %%d%u\n"
              "  store double %%v%u, ptr %%dx%u\n",
              pc, lhs, pc, mode == 3 ? "s" : "u", pc, pc, pc, ZX_NUMBER, pc, pc, pc);
      e->facts[dst] = (RegFact){.known = 1,
                                .tag = ZX_NUMBER,
                                .word = mode == 3 ? WORD_I32 : WORD_U32,
                                .has_i32 = 1,
                                .i32_id = pc};
      return;
    }
    if (mode == 5 || mode == 6) {
      address(e, pc, "a", left);
      address(e, pc, "d", dst);
      fprintf(out,
              "  %%ap%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
              "  %%ad%u = load double, ptr %%ap%u\n"
              "  %%tr%u = call double @zx_trunc.f64(double %%ad%u)\n"
              "  %%lo%u = fcmp oge double %%tr%u, %s\n"
              "  %%hi%u = fcmp ole double %%tr%u, %s\n"
              "  %%ok%u = and i1 %%lo%u, %%hi%u\n"
              "  br i1 %%ok%u, label %%hit%u, label %%dyn%u\nhit%u:\n",
              pc, pc, pc, pc, pc, pc, pc, pc,
              mode == 5 ? "0xC1E0000000000000" : "0x0000000000000000", pc, pc,
              mode == 5 ? "0x41DFFFFFFFC00000" : "0x41EFFFFFFFE00000", pc, pc, pc, pc,
              pc, pc, pc);
      fprintf(out,
              "  %%res%u = fpto%si double %%tr%u to i32\n"
              "  %%v%u = uitofp i32 %%res%u to double\n"
              "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
              "  store i32 %u, ptr %%d%u\n"
              "  store double %%v%u, ptr %%dx%u\n"
              "  br label %%join%u\ndyn%u:\n",
              pc, mode == 5 ? "s" : "u", pc, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc,
              pc);
      if (e->line) {
        emit_line_call(e);
      }
      slow_operation(e, op);
      fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
      e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER, .word = WORD_U32};
      return;
    }
    flush_line(e);
    operation(e, op);
    clear_fact(e, dst);
    return;
  }
  if (kind == ZX01_COMPARE) {
    static const char *const preds[] = {"eq",  "ne",  "slt", "sle", "sgt",
                                        "sge", "ult", "ule", "ugt", "uge"};
    if (mode >= sizeof preds / sizeof *preds) {
      flush_line(e);
      operation(e, op);
      clear_fact(e, dst);
      return;
    }
    char lhs[32], rhs[32];
    i32_load_operand(e, pc, 'a', left, lhs);
    i32_load_operand(e, pc, 'b', right, rhs);
    address(e, pc, "d", dst);
    fprintf(out,
            "  %%cmp%u = icmp %s i32 %s, %s\n"
            "  %%v%u = uitofp i1 %%cmp%u to double\n"
            "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  store i32 %u, ptr %%d%u\n"
            "  store double %%v%u, ptr %%dx%u\n",
            pc, preds[mode], lhs, rhs, pc, pc, pc, pc, ZX_BOOLEAN, pc, pc, pc);
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_BOOLEAN};
    return;
  }
  if (kind == ZX01_NEG) {
    char lhs[32];
    i32_load_operand(e, pc, 'a', left, lhs);
    address(e, pc, "d", dst);
    fprintf(out,
            "  %%res%u = sub i32 0, %s\n"
            "  %%v%u = uitofp i32 %%res%u to double\n"
            "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  store i32 %u, ptr %%d%u\n"
            "  store double %%v%u, ptr %%dx%u\n",
            pc, lhs, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
    e->facts[dst] = (RegFact){
        .known = 1, .tag = ZX_NUMBER, .word = WORD_U32, .has_i32 = 1, .i32_id = pc};
    return;
  }
  if (kind == ZX01_SDIV || kind == ZX01_UDIV || kind == ZX01_SREM ||
      kind == ZX01_UREM) {
    char lhs[32], rhs[32];
    i32_load_operand(e, pc, 'a', left, lhs);
    i32_load_operand(e, pc, 'b', right, rhs);
    address(e, pc, "d", dst);
    fprintf(out,
            "  %%nz%u = icmp ne i32 %s, 0\n"
            "  br i1 %%nz%u, label %%hit%u, label %%dyn%u\nhit%u:\n",
            pc, rhs, pc, pc, pc, pc);
    /* Managed bodies (including function-pointer calls) need the same
     * freestanding division as typed leaves. Wrapping i32 arithmetic gives
     * a zero remainder even for INT32_MIN / -1. */
    int sign = kind == ZX01_SDIV || kind == ZX01_SREM;
    int rem = kind == ZX01_SREM || kind == ZX01_UREM;
    fprintf(out, "  %%%s%u = call i32 @zx_div32(i32 %s, i32 %s, i1 %s)\n",
            rem ? "q" : "res", pc, lhs, rhs, sign ? "true" : "false");
    if (rem) {
      fprintf(out,
              "  %%product%u = mul i32 %%q%u, %s\n"
              "  %%res%u = sub i32 %s, %%product%u\n",
              pc, pc, rhs, pc, lhs, pc);
    }
    fprintf(out,
            "  %%v%u = uitofp i32 %%res%u to double\n"
            "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
            "  store i32 %u, ptr %%d%u\n"
            "  store double %%v%u, ptr %%dx%u\n"
            "  br label %%join%u\ndyn%u:\n",
            pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc, pc);
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, op);
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER, .word = WORD_U32};
    return;
  }
  const char *mnemonic = kind == ZX01_ADD    ? "add"
                         : kind == ZX01_SUB  ? "sub"
                         : kind == ZX01_MUL  ? "mul"
                         : kind == ZX01_BAND ? "and"
                         : kind == ZX01_BOR  ? "or"
                         : kind == ZX01_XOR  ? "xor"
                         : kind == ZX01_SHL  ? "shl"
                         : kind == ZX01_LSHR ? "lshr"
                         : kind == ZX01_ASHR ? "ashr"
                                             : NULL;
  if (!mnemonic) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, dst);
    return;
  }
  char lhs[32], rhs[32];
  i32_load_operand(e, pc, 'a', left, lhs);
  i32_load_operand(e, pc, 'b', right, rhs);
  if (kind == ZX01_SHL || kind == ZX01_LSHR || kind == ZX01_ASHR) {
    fprintf(out, "  %%sh%u = and i32 %s, 31\n", pc, rhs);
    snprintf(rhs, sizeof rhs, "%%sh%u", pc);
  }
  address(e, pc, "d", dst);
  fprintf(out,
          "  %%res%u = %s i32 %s, %s\n"
          "  %%v%u = uitofp i32 %%res%u to double\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n"
          "  store double %%v%u, ptr %%dx%u\n",
          pc, mnemonic, lhs, rhs, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc);
  e->facts[dst] = (RegFact){
      .known = 1, .tag = ZX_NUMBER, .word = WORD_U32, .has_i32 = 1, .i32_id = pc};
}

static void i32_argument(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  FILE *out = e->out;
  uint32_t dst = op->args[0], index = op->args[1];
  if (index >= e->f->arity) {
    flush_line(e);
    operation(e, op);
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER, .word = WORD_U32};
    return;
  }
  int known_num = e->f->parameters[index] == ZX_NUMBER;
  fprintf(out, "  %%a%u = getelementptr %%Value, ptr %%args, i32 %u\n", pc, index);
  address(e, pc, "d", dst);
  if (!known_num) {
    fprintf(
        out,
        "  %%ta%u = load i32, ptr %%a%u\n  %%na%u = icmp eq i32 %%ta%u, %u\n  br i1 "
        "%%na%u, label %%num%u, label %%dyn%u\nnum%u:\n",
        pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc);
  }
  fprintf(out,
          "  %%ax%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
          "  %%x%u = load double, ptr %%ax%u\n"
          "  %%lo%u = fcmp oge double %%x%u, 0x0000000000000000\n"
          "  %%hi%u = fcmp ole double %%x%u, 0x41EFFFFFFFE00000\n"
          "  %%in%u = and i1 %%lo%u, %%hi%u\n"
          "  br i1 %%in%u, label %%rng%u, label %%dyn%u\nrng%u:\n"
          "  %%res%u = fptoui double %%x%u to i32\n"
          "  %%rt%u = uitofp i32 %%res%u to double\n"
          "  %%ex%u = fcmp oeq double %%rt%u, %%x%u\n"
          "  br i1 %%ex%u, label %%hit%u, label %%dyn%u\nhit%u:\n"
          "  %%dx%u = getelementptr %%Value, ptr %%d%u, i32 0, i32 1\n"
          "  store i32 %u, ptr %%d%u\n"
          "  store double %%rt%u, ptr %%dx%u\n"
          "  br label %%join%u\ndyn%u:\n",
          pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc, pc,
          pc, pc, pc, pc, pc, pc, pc, pc, pc, ZX_NUMBER, pc, pc, pc, pc, pc);
  if (e->line) {
    emit_line_call(e);
  }
  slow_operation(e, op);
  fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER, .word = WORD_U32};
}

static void predicate(Emitter *e, uint32_t i, uint32_t reg) {
  FILE *out = e->out;
  RegFact f = get_fact(e, reg);
  if (f.known && f.tag == ZX_BOOLEAN) {
    address(e, i, "a", reg);
    fprintf(out,
            "  %%p%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n  %%x%u = load "
            "double, ptr %%p%u\n  %%cond%u = fcmp une double %%x%u, 0.0\n",
            i, i, i, i, i, i);
    return;
  }
  if (f.known && f.tag == ZX_NUMBER) {
    address(e, i, "a", reg);
    fprintf(out,
            "  %%p%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n  %%x%u = load "
            "double, ptr %%p%u\n  %%cond%u = fcmp one double %%x%u, 0.0\n",
            i, i, i, i, i, i);
    return;
  }
  if (f.known && (f.tag == ZX_VOID || f.tag == ZX_NULL)) {
    fprintf(out, "  %%cond%u = or i1 false, false\n", i);
    return;
  }
  if (e->storage_path) {
    /* The full truth helper reads the managed activation's registers. */
    address(e, i, "a", reg);
    fprintf(out,
            "  %%tag%u = load i32, ptr %%a%u\n"
            "  %%num%u = icmp eq i32 %%tag%u, %u\n"
            "  %%bool%u = icmp eq i32 %%tag%u, %u\n"
            "  %%ok%u = or i1 %%num%u, %%bool%u\n"
            "  br i1 %%ok%u, label %%test%u, label %%reject\ntest%u:\n"
            "  %%p%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
            "  %%x%u = load double, ptr %%p%u\n"
            "  %%cond%u = fcmp one double %%x%u, 0.0\n",
            i, i, i, i, ZX_NUMBER, i, i, ZX_BOOLEAN, i, i, i, i, i, i, i, i, i, i, i,
            i);
    return;
  }
  address(e, i, "a", reg);
  fprintf(
      out,
      "  %%cond%u = call i1 @zx_shared_register_truth(ptr %%ctx, ptr %%a%u, i32 %u)\n",
      i, i, frame_copy(e, reg, 1));
}

static void test_value(Emitter *e, const ZxInstruction *op, uint32_t i) {
  uint32_t reg = op->args[2];
  predicate(e, i, reg);
  fprintf(e->out, "  %%inv%u = xor i1 %%cond%u, true\n", i, i);
  address(e, i, "d", op->args[0]);
  fprintf(e->out,
          "  %%v%u = uitofp i1 %%%s%u to double\n  %%dx%u = getelementptr %%Value, ptr "
          "%%d%u, i32 0, i32 1\n  store i32 %u, ptr %%d%u\n  store double %%v%u, ptr "
          "%%dx%u\n",
          i, "inv", i, i, i, ZX_BOOLEAN, i, i, i);
  e->facts[op->args[0]] = (RegFact){.known = 1, .tag = ZX_BOOLEAN};
}

#include "field_slots.h"
#include "elements.h"

static void fast_helpers(FILE *out);

/* Match the ZxHeap prefix through items. Its two size_t fields take a pointer
   slot each, so the target data layout determines their offsets and widths.
   Reject all special arrays, side records (including property descriptors),
   absent elements and holes. For proven unsigned words only UINT32_MAX is
   a property name instead of an array index. */
static void dense_slot(FILE *out) {
  _Static_assert(sizeof(size_t) == sizeof(void *) &&
                     offsetof(ZxHeap, builtin) == sizeof(void *) + 2 &&
                     sizeof(((ZxHeap *)0)->builtin) == 2 &&
                     offsetof(ZxHeap, length) == sizeof(void *) + 8 &&
                     offsetof(ZxHeap, data) == 3 * sizeof(void *) + 8 &&
                     offsetof(ZxHeap, items) == 4 * sizeof(void *) + 8,
                 "update the LLVM array prefix for this heap layout");
  fputs("%Array = type {ptr, i16, i16, i32, ptr, ptr, ptr, ptr}\n"
        "define internal ptr @zx_dense_slot(ptr %base, ptr %key, i1 %unsigned) "
        "alwaysinline {\n"
        "entry:\n"
        "  %tag = load i32, ptr %base\n"
        "  %ktag = load i32, ptr %key\n",
        out);
  fprintf(out,
          "  %%array = icmp eq i32 %%tag, %u\n"
          "  %%number = icmp eq i32 %%ktag, %u\n",
          ZX_ARRAY, ZX_NUMBER);
  fputs("  %tags = and i1 %array, %number\n"
        "  br i1 %tags, label %index, label %miss\n"
        "index:\n"
        "  %kp = getelementptr %Value, ptr %key, i32 0, i32 1\n"
        "  %x = load double, ptr %kp\n"
        "  br i1 %unsigned, label %shape, label %check\n"
        "check:\n"
        "  %lo = fcmp oge double %x, 0.0\n"
        "  %hi = fcmp olt double %x, 0x41EFFFFFFFE00000\n"
        "  %range = and i1 %lo, %hi\n"
        "  br i1 %range, label %shape, label %miss\n"
        "shape:\n"
        "  %i = fptoui double %x to i32\n"
        "  %roundtrip = uitofp i32 %i to double\n"
        "  %exact = fcmp oeq double %roundtrip, %x\n"
        "  %hp = getelementptr %Value, ptr %base, i32 0, i32 1\n"
        "  %h = load ptr, ptr %hp\n"
        "  %bp = getelementptr %Array, ptr %h, i32 0, i32 2\n"
        "  %builtin = load i16, ptr %bp\n"
        "  %plain = icmp eq i16 %builtin, 0\n"
        "  %dp = getelementptr %Array, ptr %h, i32 0, i32 6\n"
        "  %data = load ptr, ptr %dp\n"
        "  %simple = icmp eq ptr %data, null\n"
        "  %lp = getelementptr %Array, ptr %h, i32 0, i32 4\n"
        "  %size = load ptr, ptr %lp\n"
        "  %length = ptrtoint ptr %size to i64\n"
        "  %offset = zext i32 %i to i64\n"
        "  %inside = icmp ult i64 %offset, %length\n"
        "  %element_index = icmp ne i32 %i, -1\n"
        "  %accepted = select i1 %unsigned, i1 %element_index, i1 %exact\n"
        "  %valid = and i1 %accepted, %inside\n"
        "  %dense = and i1 %plain, %simple\n"
        "  %ok = and i1 %valid, %dense\n"
        "  br i1 %ok, label %element, label %miss\n"
        "element:\n"
        "  %ip = getelementptr %Array, ptr %h, i32 0, i32 7\n"
        "  %items = load ptr, ptr %ip\n"
        "  %slot = getelementptr %Value, ptr %items, i64 %offset\n"
        "  %kind = load i32, ptr %slot\n"
        "  %vp = getelementptr %Value, ptr %slot, i32 0, i32 1\n"
        "  %payload = load double, ptr %vp\n"
        "  %filled = fcmp une double %payload, 1.0\n",
        out);
  /* A missing element is an undefined with the number 1. */
  fprintf(out,
          "  %%defined = icmp ne i32 %%kind, %u\n"
          "  %%present = or i1 %%defined, %%filled\n",
          ZX_VOID);
  fputs("  %result = select i1 %present, ptr %slot, ptr null\n"
        "  ret ptr %result\n"
        "miss:\n"
        "  ret ptr null\n"
        "}\n",
        out);
  /* A string stores its unit count directly. An array with a side record
     may have a logical length beyond its dense storage. Read all inputs
     before writing the result, which can reuse the receiver register. */
  fprintf(
      out,
      "define internal i1 @zx_stored_length(ptr %%base, ptr %%dst) alwaysinline {\n"
      "entry:\n"
      "  %%tag = load i32, ptr %%base\n"
      "  switch i32 %%tag, label %%miss [i32 %u, label %%read i32 %u, label %%array]\n"
      "array:\n"
      "  %%ap = getelementptr %%Value, ptr %%base, i32 0, i32 1\n"
      "  %%a = load ptr, ptr %%ap\n"
      "  %%bp = getelementptr %%Array, ptr %%a, i32 0, i32 2\n"
      "  %%builtin = load i16, ptr %%bp\n"
      "  %%plain = icmp eq i16 %%builtin, 0\n"
      "  %%dp = getelementptr %%Array, ptr %%a, i32 0, i32 6\n"
      "  %%data = load ptr, ptr %%dp\n"
      "  %%simple = icmp eq ptr %%data, null\n"
      "  %%dense = and i1 %%plain, %%simple\n"
      "  br i1 %%dense, label %%read, label %%miss\n"
      "read:\n"
      "  %%hp = getelementptr %%Value, ptr %%base, i32 0, i32 1\n"
      "  %%h = load ptr, ptr %%hp\n"
      "  %%lp = getelementptr %%Array, ptr %%h, i32 0, i32 4\n"
      "  %%size = load ptr, ptr %%lp\n"
      "  %%length = ptrtoint ptr %%size to i64\n"
      "  %%n = uitofp i64 %%length to double\n"
      "  %%payload = getelementptr %%Value, ptr %%dst, i32 0, i32 1\n"
      "  store i32 %u, ptr %%dst\n"
      "  store double %%n, ptr %%payload\n"
      "  ret i1 true\n"
      "miss:\n"
      "  ret i1 false\n"
      "}\n",
      ZX_STRING, ZX_ARRAY, ZX_NUMBER);
  /* UNIT_AT reads one unsigned code unit, including from byte strings. Check
     tags before dereferencing and bounds before converting to an integer.
     Truncation maps negative fractions above -1 to the first element. */
  fprintf(out,
          "define internal i1 @zx_stored_unit(ptr %%base, ptr %%key, ptr %%dst) "
          "alwaysinline {\n"
          "entry:\n"
          "  %%tag = load i32, ptr %%base\n"
          "  %%ktag = load i32, ptr %%key\n"
          "  %%text = icmp eq i32 %%tag, %u\n"
          "  %%number = icmp eq i32 %%ktag, %u\n"
          "  %%valid = and i1 %%text, %%number\n"
          "  br i1 %%valid, label %%bounds, label %%miss\n"
          "bounds:\n"
          "  %%hp = getelementptr %%Value, ptr %%base, i32 0, i32 1\n"
          "  %%h = load ptr, ptr %%hp\n"
          "  %%lp = getelementptr %%Text, ptr %%h, i32 0, i32 4\n"
          "  %%size = load ptr, ptr %%lp\n"
          "  %%length = ptrtoint ptr %%size to i64\n"
          "  %%limit = uitofp i64 %%length to double\n"
          "  %%kp = getelementptr %%Value, ptr %%key, i32 0, i32 1\n"
          "  %%x = load double, ptr %%kp\n"
          "  %%index = call double @zx_trunc.f64(double %%x)\n"
          "  %%lo = fcmp oge double %%index, 0.0\n"
          "  %%hi = fcmp olt double %%index, %%limit\n"
          "  %%inside = and i1 %%lo, %%hi\n"
          "  br i1 %%inside, label %%read, label %%done\n"
          "read:\n"
          "  %%i = fptoui double %%index to i64\n"
          "  %%tp = getelementptr %%Text, ptr %%h, i32 0, i32 6\n"
          "  %%units = load ptr, ptr %%tp\n"
          "  %%slot = getelementptr i16, ptr %%units, i64 %%i\n"
          "  %%unit = load i16, ptr %%slot\n"
          "  %%n = uitofp i16 %%unit to double\n"
          "  br label %%done\n"
          "done:\n"
          "  %%result = phi double [ %%n, %%read ], [ 0x7FF8000000000000, %%bounds ]\n"
          "  %%payload = getelementptr %%Value, ptr %%dst, i32 0, i32 1\n"
          "  store i32 %u, ptr %%dst\n"
          "  store double %%result, ptr %%payload\n"
          "  ret i1 true\n"
          "miss:\n"
          "  ret i1 false\n"
          "}\n",
          ZX_STRING, ZX_NUMBER, ZX_NUMBER);
  fixed_elements(out);
  field_slot(out);
  fast_helpers(out);
}

/* The code unit at an exact index inside a string, or -1. A string's length
   and text are at the offsets dense_slot checks for an array. */
static void string_unit(FILE *out) {
  _Static_assert(offsetof(ZxHeap, text) == offsetof(ZxHeap, data),
                 "update the LLVM string prefix for this heap layout");
  fprintf(out,
          "define internal i32 @zx_string_unit(ptr %%base, ptr %%key) alwaysinline {\n"
          "entry:\n"
          "  %%tag = load i32, ptr %%base\n"
          "  %%ktag = load i32, ptr %%key\n"
          "  %%string = icmp eq i32 %%tag, %u\n"
          "  %%number = icmp eq i32 %%ktag, %u\n",
          ZX_STRING, ZX_NUMBER);
  fputs("  %tags = and i1 %string, %number\n"
        "  br i1 %tags, label %index, label %miss\n"
        "index:\n"
        "  %kp = getelementptr %Value, ptr %key, i32 0, i32 1\n"
        "  %x = load double, ptr %kp\n"
        "  %lo = fcmp oge double %x, 0.0\n"
        "  %hi = fcmp olt double %x, 0x41EFFFFFFFE00000\n"
        "  %range = and i1 %lo, %hi\n"
        "  br i1 %range, label %shape, label %miss\n"
        "shape:\n"
        "  %i = fptoui double %x to i32\n"
        "  %back = uitofp i32 %i to double\n"
        "  %exact = fcmp oeq double %back, %x\n"
        "  %hp = getelementptr %Value, ptr %base, i32 0, i32 1\n"
        "  %h = load ptr, ptr %hp\n"
        "  %lp = getelementptr %Array, ptr %h, i32 0, i32 4\n"
        "  %size = load ptr, ptr %lp\n"
        "  %length = ptrtoint ptr %size to i64\n"
        "  %offset = zext i32 %i to i64\n"
        "  %inside = icmp ult i64 %offset, %length\n"
        "  %dp = getelementptr %Array, ptr %h, i32 0, i32 6\n"
        "  %text = load ptr, ptr %dp\n"
        "  %held = icmp ne ptr %text, null\n"
        "  %bounded = and i1 %exact, %inside\n"
        "  %valid = and i1 %bounded, %held\n"
        "  br i1 %valid, label %read, label %miss\n"
        "read:\n"
        "  %up = getelementptr i16, ptr %text, i64 %offset\n"
        "  %unit = load i16, ptr %up\n"
        "  %wide = zext i16 %unit to i32\n"
        "  ret i32 %wide\n"
        "miss:\n"
        "  ret i32 -1\n"
        "}\n",
        out);
}

#include "text_reads.h"

/* A borrowed slot is valid only on a straight-line edge where neither input
   is replaced. Only direct numeric operations and register copies may intervene.
   operation() clears the slot on the dynamic edge of each guarded operation. */
static uint32_t paired_store(const ZxFunction *f, const unsigned char *label,
                             uint32_t pc) {
  const uint32_t *get = f->code[pc].args;
  if (get[0] == get[1] || get[0] == get[2]) {
    return 0;
  }
  for (uint32_t i = pc + 1; i < f->length && !label[i]; i++) {
    const ZxInstruction *op = f->code + i;
    const uint32_t *a = op->args;
    if (op->op == ZX_OP_SET) {
      return a[0] == get[1] && a[1] == get[2] ? i : 0;
    }
    if ((op->op != ZX_OP_MOVE && op->op != ZX_OP_NUMBER && op->op != ZX_OP_ARITH) ||
        ((op->op != ZX_OP_MOVE || a[0] != a[1]) &&
         (a[0] == get[1] || a[0] == get[2]))) {
      break;
    }
  }
  return 0;
}

/* Use the low byte of a proven word. If the producer needed a dynamic
   edge, its signed or unsigned result still fits in i64 at the join. */
static void store_byte(Emitter *e, uint32_t pc, uint32_t src) {
  FILE *out = e->out;
  RegFact value = get_fact(e, src);
  fprintf(out,
          "  %%byte%u = load ptr, ptr %%borrow\n"
          "  %%held%u = icmp ne ptr %%byte%u, null\n"
          "  br i1 %%held%u, label %%write%u, label %%lookup%u\nwrite%u:\n",
          pc, pc, pc, pc, pc, pc, pc);
  if (value.has_i32) {
    fprintf(out, "  %%low%u = trunc i32 %%res%u to i8\n", pc, value.i32_id);
  } else {
    address(e, pc, "src", src);
    fprintf(out,
            "  %%xp%u = getelementptr %%Value, ptr %%src%u, i32 0, i32 1\n"
            "  %%x%u = load double, ptr %%xp%u\n"
            "  %%word%u = fptosi double %%x%u to i64\n"
            "  %%low%u = trunc i64 %%word%u to i8\n",
            pc, pc, pc, pc, pc, pc, pc, pc);
  }
  fprintf(out,
          "  store i8 %%low%u, ptr %%byte%u\n"
          "  br label %%join%u\nlookup%u:\n",
          pc, pc, pc, pc);
}

/* Preserve the original operation and its source location for receivers
   outside the direct storage cases, including type errors. */
static void emit_storage_read(Emitter *e, const ZxInstruction *op,
                              const ZxInstruction *read, uint32_t pc, int dead) {
  int builtin = read->op == ZX_OP_CALL;
  uint32_t dst = read->args[0], base = read->args[builtin ? 2 : 1];
  e->byte_store = 0;
  if (!dead) {
    flush_line(e);
    operation(e, op);
  }
  FILE *out = e->out;
  if (read != op + 1) {
    const uint32_t *move = op[1].args;
    copy_register(e, pc + 1, move[0], move[1]);
    e->facts[move[0]] = get_fact(e, move[1]);
  }
  e->uses_dense_slot = 1;
  address(e, pc, "base", base);
  address(e, pc, "dst", dst);
  if (builtin && op->args[1] == ZX_BUILTIN_UNIT_AT) {
    address(e, pc, "key", read->args[3]);
    fprintf(
        out,
        "  %%ok%u = call i1 @zx_stored_unit(ptr %%base%u, ptr %%key%u, ptr %%dst%u)\n",
        pc, pc, pc, pc);
  } else {
    fprintf(out, "  %%ok%u = call i1 @zx_stored_length(ptr %%base%u, ptr %%dst%u)\n",
            pc, pc, pc);
  }
  fprintf(out, "  br i1 %%ok%u, label %%join%u, label %%dyn%u\ndyn%u:\n", pc, pc, pc,
          pc);
  if (e->line) {
    emit_line_call(e);
  }
  if (dead) {
    slow_operation(e, op);
  }
  slow_operation(e, read);
  fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  clear_fact(e, op->args[0]);
  if (builtin) {
    /* Both builtins always return a number on success. */
    e->facts[dst] = (RegFact){.known = 1, .tag = ZX_NUMBER};
  } else {
    clear_fact(e, dst);
  }
}

/* A copy leaves its value in both registers, so a read may name either. */
static int reads_copy(const ZxInstruction *move, uint32_t reg) {
  return reg == move->args[0] || reg == move->args[1];
}

/* Only fold a constant key on a straight-line edge. Guest snapshots have
   no string pool. Keep the original lookup for every other receiver. */
static uint32_t length_property(Emitter *e, const ZxInstruction *op, uint32_t pc,
                                const unsigned char *label) {
  const ZxProgram *p = e->calls ? e->calls->program : NULL;
  uint32_t key = op->args[0], index = op->args[1];
  if (!p || index >= p->string_count || e->f->length - pc < 2 || label[pc + 1]) {
    return 0;
  }
  /* A receiver copy may separate the literal from the read. Neither end of
     the copy can alias the key, which may only be materialized on a miss. */
  uint32_t offset = 1;
  if (op[1].op == ZX_OP_MOVE && op[1].args[0] != key && op[1].args[1] != key &&
      e->f->length - pc >= 3 && !label[pc + 2]) {
    offset = 2;
  }
  const uint32_t *get = op[offset].args;
  if (op[offset].op != ZX_OP_GET || get[2] != key || get[1] == key ||
      (offset == 2 && !reads_copy(op + 1, get[1]))) {
    return 0;
  }
  static const uint16_t name[] = {'l', 'e', 'n', 'g', 't', 'h'};
  const ZxHeap *text = p->strings[index].heap;
  if (text->length != sizeof name / sizeof *name ||
      memcmp(text->text, name, sizeof name)) {
    return 0;
  }
  int dead = get[0] == key || register_dead_after(e->f, pc + offset + 1, key);
  emit_storage_read(e, op, op + offset, pc, dead);
  return offset;
}

static void indexed(Emitter *e, const ZxInstruction *op, uint32_t pc,
                    const unsigned char *label) {
  FILE *out = e->out;
  int read = op->op == ZX_OP_GET;
  const uint32_t *a = op->args;
  uint32_t key = a[read ? 2 : 1];
  RegFact fact = get_fact(e, key);
  int dense = fact.known && fact.tag == ZX_NUMBER;
  uint32_t pair = read ? paired_store(e->f, label, pc) : 0;
  int reuse = !read && e->byte_store && e->byte_store == pc && get_fact(e, a[2]).word;
  int field = !dense && !pair && !reuse && !e->storage_path && !e->byte_store &&
              field_site(e, key);
  e->byte_store = 0;
  if (reuse) {
    store_byte(e, pc, a[2]);
  }
  if (dense) {
    e->uses_dense_slot = 1;
    address(e, pc, "base", a[read ? 1 : 0]);
    address(e, pc, "key", key);
    address(e, pc, "reg", a[read ? 0 : 2]);
    fprintf(out,
            "  %%slot%u = call ptr @zx_dense_slot(ptr %%base%u, ptr %%key%u, i1 %s)\n"
            "  %%ok%u = icmp ne ptr %%slot%u, null\n"
            "  br i1 %%ok%u, label %%hit%u, label %%typed%u\nhit%u:\n"
            "  call void @zx_value_copy(ptr %%%s%u, ptr %%%s%u)\n",
            pc, pc, pc, fact.word & WORD_U32 ? "true" : "false", pc, pc, pc, pc, pc, pc,
            read ? "reg" : "slot", pc, read ? "slot" : "reg", pc);
    fprintf(out,
            "  br label %%direct%u\ntyped%u:\n"
            "  %%done%u = call i1 @zx_%s_element(ptr %%base%u, ptr %%key%u, ptr "
            "%%reg%u, i1 %s)\n"
            "  br i1 %%done%u, label %%direct%u, label %%%s%u\n",
            pc, pc, pc, read ? "read" : "write", pc, pc, pc,
            fact.word & WORD_U32 ? "true" : "false", pc, pc, read ? "text" : "dyn", pc);
    if (read) {
      fprintf(out,
              "text%u:\n"
              "  %%letter%u = call i1 @zx_text_letter(ptr %%ctx, ptr %%base%u, ptr "
              "%%key%u, ptr %%reg%u)\n"
              "  br i1 %%letter%u, label %%direct%u, label %%dyn%u\n",
              pc, pc, pc, pc, pc, pc, pc, pc);
    }
    fprintf(out, "direct%u:\n", pc);
    if (pair) {
      fputs("  store ptr null, ptr %borrow\n", out);
    }
    fprintf(out, "  br label %%join%u\ndyn%u:\n", pc, pc);
  }
  if (dense || reuse) {
    if (e->line) {
      emit_line_call(e);
    }
  } else {
    flush_line(e);
  }
  if (pair) {
    const ZxInstruction *wire = frame_operands(e, op);
    fprintf(out,
            "  %%access%u = call ptr @zx_ir_byte_get(ptr %%ctx, ptr getelementptr "
            "(i32, ptr @args%u, i32 %u))\n",
            pc, e->id, operands(e, wire));
    fprintf(out, "  store ptr %%access%u, ptr %%borrow\n", pc);
    if (!dense) {
      runtime_runs(e);
    } else if (e->homes) {
      fputs("  call void @zx_ir_poll(ptr %ctx)\n", out);
    }
    e->byte_store = pair;
  } else if (dense || reuse) {
    slow_operation(e, op);
  } else if (field) {
    field_access(e, op, pc, read);
  } else {
    operation(e, op);
  }
  if (dense || reuse) {
    fprintf(out, "  br label %%join%u\njoin%u:\n", pc, pc);
  }
  if (read) {
    clear_fact(e, a[0]);
  }
}

/* Use the same conservative CFG facts as body emission. A numeric result must
 * be established at every return; a signature, recursive edge or one incoming
 * block argument cannot supply this proof. Debug scopes can mutate live slots. */
static int number_result(const ZxFunction *f) {
  unsigned char *label = calloc((size_t)f->length + 1, 1);
  FlowFact *state = calloc(f->registers ? f->registers : 1, sizeof *state);
  if (!label || !state) {
    zx_error("out of memory");
  }
  int returns = 0, number = 1;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP) {
      label[op->args[op->op == ZX_OP_BRANCH]] = 1;
    }
    if (op->op == ZX_OP_BRANCH || op->op == ZX_OP_JUMP || op->op == ZX_OP_RETURN) {
      label[pc + 1] = 1;
    }
  }
  RegisterFlow flow = number ? register_flow(f, label, NULL, f) : (RegisterFlow){0};
  for (uint32_t pc = 0; number && pc < f->length; pc++) {
    if (label[pc]) {
      if (flow.entry && flow.entry[pc]) {
        memcpy(state, flow.entry[pc], f->registers * sizeof *state);
      } else {
        memset(state, 0, f->registers * sizeof *state);
      }
    }
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_RETURN) {
      returns++;
      number &= (state[op->args[0]].kind & FLOW_NUMBER) != 0;
    }
    flow_step(f, op, state, NULL, f);
  }
  free(flow.entry);
  free(flow.storage);
  free(label);
  free(state);
  return number && returns;
}

/* A straight-line leaf may use only numeric values and operations that cannot
 * allocate, throw, call, poll or inspect a frame. This deliberately excludes
 * division, conversions, branches, debug scopes and all heap/global accesses.
 * Use the same walk for proof and emission so an accepted opcode cannot gain
 * an unchecked lowering. Zero denotes an unknown slot; other IDs name SSA
 * arguments or numeric instructions, preserving aliases and local rebinding. */
static void leaf_value(FILE *out, uint32_t value, uint32_t arity) {
  if (value <= arity) {
    fprintf(out, "%%arg%u", value - 1);
  } else {
    fprintf(out, "%%leafv%u", value);
  }
}

static int scalar_leaf(FILE *out, const ZxFunction *f) {
  uint32_t *regs = calloc(f->registers ? f->registers : 1, sizeof *regs);
  uint32_t *locals = calloc(f->locals ? f->locals : 1, sizeof *locals);
  if (!regs || !locals) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->arity; i++) {
    locals[i] = i + 1;
  }
  int returned = 0, valid = 1;
  for (uint32_t pc = 0; valid && pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    const uint32_t *a = op->args;
    uint32_t value = f->arity + pc + 1;
    if (returned) {
      valid = 0;
      break;
    }
    switch (op->op) {
    case ZX_OP_LINE:
      break;
    case ZX_OP_UNDEFINED:
      regs[a[0]] = 0;
      break;
    case ZX_OP_CLEAR:
      memset(regs + a[0], 0, a[1] * sizeof *regs);
      break;
    case ZX_OP_ARGUMENT:
      regs[a[0]] = a[1] < f->arity ? a[1] + 1 : 0;
      break;
    case ZX_OP_LOCAL_GET:
      regs[a[0]] = locals[a[1]];
      break;
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW:
      locals[a[0]] = regs[a[1]];
      break;
    case ZX_OP_MOVE:
      regs[a[0]] = regs[a[1]];
      break;
    case ZX_OP_NUMBER:
      if (out) {
        fprintf(out, "  %%leafv%u = bitcast i64 %" PRIu64 " to double\n", value,
                (uint64_t)a[1] | ((uint64_t)a[2] << 32));
      }
      regs[a[0]] = value;
      break;
    case ZX_OP_ARITH:
      if (a[1] > 2 || !regs[a[2]] || !regs[a[3]]) {
        valid = 0;
        break;
      }
      if (out) {
        fprintf(out, "  %%leafv%u = %s double ", value, number_ops[a[1]]);
        leaf_value(out, regs[a[2]], f->arity);
        fputs(", ", out);
        leaf_value(out, regs[a[3]], f->arity);
        fputc('\n', out);
      }
      regs[a[0]] = value;
      break;
    case ZX_OP_UNARY:
      if ((a[1] != 1 && a[1] != 2) || !regs[a[2]]) {
        valid = 0;
        break;
      }
      if (a[1] == 2) {
        regs[a[0]] = regs[a[2]];
      } else {
        if (out) {
          fprintf(out, "  %%leafv%u = fneg double ", value);
          leaf_value(out, regs[a[2]], f->arity);
          fputc('\n', out);
        }
        regs[a[0]] = value;
      }
      break;
    case ZX_OP_RETURN:
      valid = regs[a[0]] != 0;
      returned = 1;
      if (out && valid) {
        fputs("  ret double ", out);
        leaf_value(out, regs[a[0]], f->arity);
        fputc('\n', out);
      }
      break;
    default:
      valid = 0;
      break;
    }
  }
  free(regs);
  free(locals);
  return valid && returned;
}

static int scalar_function(const ZxFunction *f) {
  if (!f->arity || f->arity > 8 || f->captures || f->result == ZX_RESULT_ASYNC ||
      f->result == ZX_RESULT_PACK) {
    return 0;
  }
  for (uint32_t a = 0; a < f->arity; a++) {
    if (f->parameters[a] != ZX_NUMBER) {
      return 0;
    }
  }
  return 1;
}

/* Group ordinals name LLVM symbols; guards and runtime frames retain original
 * verified function IDs. Snapshot bindings are hints checked at every call. */
static uint32_t call_target(const NativeCalls *calls, uint32_t id) {
  if (!calls->runtime_ids) {
    return id + 1;
  }
  for (uint32_t i = 0; i < calls->program->function_count; i++) {
    if (calls->runtime_ids[i] == id) {
      return i + 1;
    }
  }
  return 0;
}

static uint32_t binding_target(const NativeCalls *calls, uint32_t module,
                               uint32_t slot) {
  if (calls->bindings) {
    return calls->bindings[module][slot];
  }
  for (uint32_t i = 0; i < calls->hint_count; i++) {
    const CompilerNativeBinding *hint = calls->hints + i;
    if (hint->module == module && hint->slot == slot) {
      return hint->function + 1;
    }
  }
  return 0;
}

/* The operation that gives the register REG its value at PC, if every way to PC has
 * run it. TARGETS marks where jumps go. A class has some work between the function
 * and the slot it goes into. */
static const ZxInstruction *slot_value(const ZxFunction *f,
                                       const unsigned char *targets, uint32_t pc,
                                       uint32_t reg) {
  for (uint32_t seen = 0; pc && !targets[pc] && seen < 64; seen++) {
    const ZxInstruction *op = f->code + --pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH || op->op == ZX_OP_CLEAR) {
      break;
    }
    if (op->op != ZX_OP_LINE && op->count && op->args[0] == reg) {
      /* The first word of some operations is no register that they write. */
      return op->op == ZX_OP_SET || op->op == ZX_OP_GLOBAL_SET ? NULL : op;
    }
  }
  return NULL;
}

static unsigned char *jump_targets(const ZxFunction *f) {
  unsigned char *targets = calloc((size_t)f->length + 1, 1);
  if (!targets) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      targets[op->args[op->op == ZX_OP_BRANCH]] = 1;
    }
  }
  return targets;
}

/* A slot whose sole write copies another slot, as an export publishing a
 * module function does, until the copied slot's candidate is known. */
enum { SLOT_COPY = UINT32_MAX - 1 };

typedef struct {
  uint32_t module, slot, from_module, from_slot;
} SlotCopy;

/* The function that fills a module's slots. The linker gives a C unit whose static
 * data another unit may need early an entry that only calls the real one. */
static uint32_t slot_writer(const ZxProgram *p, uint32_t module) {
  uint32_t init = p->modules[module].init;
  if (init < p->function_count) {
    const ZxFunction *f = p->functions + init;
    const ZxInstruction *op = f->code;
    if (f->length && f->length <= 4 && op->count == 2 &&
        (op->op == ZX_OP_DIRECT ||
         (op->op == ZX_OP_CLOSURE && f->length > 1 && op[1].op == ZX_OP_CALL &&
          op[1].count == 2 && op[1].args[1] == op->args[0])) &&
        p->functions[op->args[1]].module == module) {
      return op->args[1];
    }
  }
  return init;
}

/* Whether no code reads or writes the locals of a running function by name. Code
 * that arrives later can only do so with the library that is then linked too. A
 * body that is not decoded yet, or an image loaded while running, could. */
static int hides_locals(const ZxProgram *p) {
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *f = p->functions + i;
    if (f->body || (f->length && !f->code)) {
      return 0;
    }
    for (uint32_t k = 0; k < f->length; k++) {
      const ZxInstruction *op = f->code + k;
      if (op->op == ZX_OP_BUILTIN && (op->args[1] == ZX_BUILTIN_FRAME_LOCAL ||
                                      op->args[1] == ZX_BUILTIN_SET_FRAME_LOCAL ||
                                      op->args[1] == ZX_BUILTIN_DYNAMIC_IMPORT)) {
        return 0;
      }
    }
  }
  return 1;
}

/* Select candidate identities from module slots whose sole write publishes a
 * fresh capture-free closure, or copies a slot that does. Exported slots
 * qualify the same way, so calls that cross a module boundary through an
 * import keep the guard: a live identity check at the call covers rebinding,
 * host mutation and early reads. Never infer identity from a signature. */
static NativeCalls native_calls(const ZxProgram *p, const unsigned char *selected,
                                const unsigned char *typed) {
  NativeCalls calls = {.program = p, .selected = selected, .typed = typed};
  int wide = p->string_count > UINT16_MAX || p->module_count > UINT16_MAX;
  for (uint32_t m = 0; m < p->module_count; m++) {
    wide |= p->modules[m].slots > UINT16_MAX;
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    wide |= p->functions[i].registers > UINT16_MAX;
    wide |= p->functions[i].captures > UINT16_MAX;
  }
  calls.narrow = !wide;
  calls.hidden_locals = hides_locals(p);
  calls.bindings = calloc(p->module_count, sizeof *calls.bindings);
  calls.scalar = calloc(p->function_count, 1);
  calls.number_result = calloc(p->function_count, 1);
  if (!calls.bindings || !calls.scalar || !calls.number_result) {
    zx_error("out of memory");
  }
  uint32_t *writers = calloc(p->module_count + (size_t)1, sizeof *writers);
  if (!writers) {
    zx_error("out of memory");
  }
  for (uint32_t m = 0; m < p->module_count; m++) {
    writers[m] = slot_writer(p, m);
    calls.bindings[m] =
        calloc(p->modules[m].slots ? p->modules[m].slots : 1, sizeof **calls.bindings);
    if (!calls.bindings[m]) {
      zx_error("out of memory");
    }
  }
  SlotCopy *copies = NULL;
  size_t copy_count = 0, copy_capacity = 0;
  for (uint32_t id = 0; id < p->function_count; id++) {
    const ZxFunction *f = p->functions + id;
    calls.scalar[id] = scalar_function(f) && (!selected || selected[id]);
    calls.number_result[id] = calls.scalar[id] && number_result(f);
    unsigned char *targets = NULL;
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = f->code + pc;
      if (op->op != ZX_OP_GLOBAL_SET) {
        continue;
      }
      const uint32_t *a = op->args;
      uint32_t *slot = &calls.bindings[a[0]][a[1]];
      uint32_t target = 0;
      targets = targets ? targets : jump_targets(f);
      const ZxInstruction *make = slot_value(f, targets, pc, a[2]);
      if (make && writers[a[0]] == id && make->op == ZX_OP_CLOSURE &&
          make->count == 2 && !p->functions[make->args[1]].captures) {
        target = make->args[1] + 1;
      } else if (make == op - 1 && make->op == ZX_OP_GLOBAL_GET && make->count == 3) {
        if (copy_count == copy_capacity) {
          copy_capacity = copy_capacity ? copy_capacity * 2 : 16;
          copies = realloc(copies, copy_capacity * sizeof *copies);
          if (!copies) {
            zx_error("out of memory");
          }
        }
        copies[copy_count++] = (SlotCopy){a[0], a[1], make->args[1], make->args[2]};
        target = SLOT_COPY;
      }
      *slot = *slot ? UINT32_MAX : target ? target : UINT32_MAX;
    }
    free(targets);
  }
  /* Resolve copies of copies in order; each pass settles at least one link. */
  for (int changed = 1; changed;) {
    changed = 0;
    for (size_t i = 0; i < copy_count; i++) {
      const SlotCopy *copy = copies + i;
      uint32_t *slot = &calls.bindings[copy->module][copy->slot];
      uint32_t source = copy->from_module < p->module_count &&
                                copy->from_slot < p->modules[copy->from_module].slots
                            ? calls.bindings[copy->from_module][copy->from_slot]
                            : UINT32_MAX;
      if (*slot == SLOT_COPY && source != SLOT_COPY) {
        *slot = source;
        changed = 1;
      }
    }
  }
  free(copies);
  free(writers);
  for (uint32_t m = 0; m < p->module_count; m++) {
    for (uint32_t i = 0; i < p->modules[m].slots; i++) {
      if (calls.bindings[m][i] == UINT32_MAX || calls.bindings[m][i] == SLOT_COPY) {
        calls.bindings[m][i] = 0;
      }
    }
  }
  return calls;
}

static void literal(Emitter *e, const ZxInstruction *op, uint32_t i) {
  FILE *out = e->out;
  const uint32_t *a = op->args;
  unsigned tag = op->op == ZX_OP_NUMBER    ? ZX_NUMBER
                 : op->op == ZX_OP_BOOLEAN ? ZX_BOOLEAN
                 : op->op == ZX_OP_NULL    ? ZX_NULL
                                           : ZX_VOID;
  uint64_t bits = tag == ZX_NUMBER            ? ((uint64_t)a[2] << 32) | a[1]
                  : tag == ZX_BOOLEAN && a[1] ? UINT64_C(0x3ff0000000000000)
                                              : 0;
  address(e, i, "d", a[0]);
  fprintf(out, "  store %%Value {i32 %u, double 0x%016" PRIX64 "}, ptr %%d%u\n", tag,
          bits, i);
  if (tag == ZX_NUMBER) {
    e->facts[a[0]] = fact_number_const(bits);
  } else {
    e->facts[a[0]] = (RegFact){.known = 1, .tag = (unsigned char)tag};
  }
}

/* Ranges that are emptied one after another take one call with a bit for each register.
 * Gives the bits from the first register on, or 0. */
static uint64_t clear_mask(const ZxFunction *f, uint32_t *from,
                           const unsigned char *label, uint32_t *first) {
  uint32_t end = *from + 1, last = 0;
  while (*from && !label[*from] && f->code[*from - 1].op == ZX_OP_CLEAR) {
    --*from;
  }
  while (end < f->length && !label[end] && f->code[end].op == ZX_OP_CLEAR) {
    end++;
  }
  *first = UINT32_MAX;
  for (uint32_t i = *from; i < end; i++) {
    const uint32_t *a = f->code[i].args;
    if (a[1]) {
      *first = a[0] < *first ? a[0] : *first;
      last = a[0] + a[1] > last ? a[0] + a[1] : last;
    }
  }
  if (end - *from < 2 || last < *first || last - *first > 64) {
    return 0;
  }
  uint64_t mask = 0;
  for (uint32_t i = *from; i < end; i++) {
    for (uint32_t j = 0; j < f->code[i].args[1]; j++) {
      mask |= UINT64_C(1) << (f->code[i].args[0] + j - *first);
    }
  }
  return mask;
}

static void clear_registers(Emitter *e, const ZxInstruction *op, uint32_t i,
                            const unsigned char *label) {
  FILE *out = e->out;
  const ZxFunction *f = e->f;
  const uint32_t *a = op->args;
  if (a[0] > f->registers || a[1] > f->registers - a[0]) {
    zx_error("bad native register range");
  }
  uint32_t from = i, first;
  /* Without LABEL each range is emptied by itself. */
  uint64_t mask = label ? clear_mask(f, &from, label, &first) : 0;
  if (mask) {
    if (from == i) {
      address(e, i, "d", first);
      fprintf(out, "  call void @zx_release_registers(ptr %%d%u, i64 %" PRIu64 ")\n", i,
              mask);
    }
  } else if (a[1] > 16) {
    address(e, i, "d", a[0]);
    fprintf(out,
            "  %%szp%u = getelementptr %%Value, ptr null, i32 %u\n"
            "  %%sz%u = ptrtoint ptr %%szp%u to i64\n"
            "  call void @llvm.memset.p0.i64(ptr %%d%u, i8 0, i64 %%sz%u, i1 "
            "false)\n",
            i, a[1], i, i, i, i);
  } else if (a[1]) {
    address(e, i, "d", a[0]);
    fprintf(out, "  store [%u x %%Value] zeroinitializer, ptr %%d%u\n", a[1], i);
  }
  for (uint32_t j = 0; j < a[1]; j++) {
    e->facts[a[0] + j] = (RegFact){.known = 1, .tag = ZX_VOID};
  }
}

/* Matching F64 and BOOL unboxes keep the exact payload, even if the
 * destination overlaps the source. Only a failed check needs the original
 * operation and its source location. The private path can still decline. */
static void unbox_value(Emitter *e, const ZxInstruction *op, uint32_t i) {
  const uint32_t *a = op->args;
  RegFact input = get_fact(e, a[2]);
  if (a[1] != ZX01_F64 && a[1] != ZX01_BOOL) {
    flush_line(e);
    operation(e, op);
    clear_fact(e, a[0]);
    return;
  }
  unsigned tag = a[1] == ZX01_F64 ? ZX_NUMBER : ZX_BOOLEAN;
  if (input.known && input.tag == tag) {
    copy_register(e, i, a[0], a[2]);
    e->facts[a[0]] = input;
    return;
  }
  FILE *out = e->out;
  address(e, i, "src", a[2]);
  fprintf(out,
          "  %%tag%u = load i32, ptr %%src%u\n"
          "  %%ok%u = icmp eq i32 %%tag%u, %u\n"
          "  br i1 %%ok%u, label %%unbox%u, label %%bad%u\nbad%u:\n",
          i, i, i, i, tag, i, i, i, i);
  if (e->storage_path) {
    fputs("  br label %reject\n", out);
  } else {
    if (e->line) {
      emit_line_call(e);
    }
    slow_operation(e, op);
    fprintf(out, "  br label %%join%u\n", i);
  }
  fprintf(out, "unbox%u:\n", i);
  copy_register(e, i, a[0], a[2]);
  if (!e->storage_path) {
    fprintf(out, "  br label %%join%u\njoin%u:\n", i, i);
  }
  e->facts[a[0]] = (RegFact){.known = 1, .tag = tag};
}

#include "storage_paths.h"
#include "register_copies.h"
#include "counted_ends.h"
#include "text_append.h"
#include "builtin_calls.h"
#include "number_homes.h"
#include "loop_paths.h"

/* A verified DIRECT edge already has an exact signature, including for a
 * numeric callee with a managed body. Only dynamic calls need scalar_call's
 * argument guards. Fully typed bodies have a separate calling convention. */
static int direct_body_target(const NativeCalls *calls, uint32_t t) {
  return calls && t < calls->program->function_count &&
         (!calls->selected || calls->selected[t]) && !(calls->typed && calls->typed[t]);
}

/* Scalar parameters cross this LLVM-only ABI unboxed. A result stays boxed
 * unless every return has an independent numeric proof. Reuse managed slots so
 * large recursive frames retain the ordinary executor's native stack budget. */
/* Capture through the established provider rather than nonportable libc
 * memory streams. The private stream is closed before any real unit is emitted. */
static char *native_read_stream(FILE *stream, size_t *size) {
  if (fflush(stream) || fseek(stream, 0, SEEK_END)) {
    zx_error("native emission stream failed");
  }
  long end = ftell(stream);
  if (end < 0 || (size_t)end == SIZE_MAX) {
    zx_error("native emission size overflow");
  }
  *size = (size_t)end;
  char *text = malloc(*size + 1);
  if (!text || fseek(stream, 0, SEEK_SET) || fread(text, 1, *size, stream) != *size ||
      fclose(stream)) {
    zx_error("native emission stream failed");
  }
  text[*size] = 0;
  return text;
}

static void scalar_leaf_bounded(FILE *, const ZxFunction *, uint32_t,
                                const NativeCalls *);

static void scalar_entry(FILE *out, const ZxFunction *f, uint32_t id,
                         uint32_t runtime_id, uint32_t context_size, int numeric,
                         const NativeCalls *calls) {
  char *leaf_text = NULL;
  size_t leaf_size = 0, leaf_lines = 0;
  int leaf = numeric && scalar_leaf(NULL, f);
  if (leaf) {
    FILE *stream = host_tmpfile();
    if (!stream || !scalar_leaf(stream, f)) {
      zx_error("native leaf emission failed");
    }
    leaf_text = native_read_stream(stream, &leaf_size);
    for (size_t at = 0; at < leaf_size; at++) {
      leaf_lines += leaf_text[at] == '\n';
    }
    if (leaf_lines > 512) {
      scalar_leaf_bounded(out, f, id, calls);
    }
  }
  fprintf(out, "define %s%s @scalar_zx_%u(ptr %%parent, ptr %%closure",
          calls && calls->unit_bindings ? "hidden " : "internal ",
          numeric ? "double" : "%Value", id);
  for (uint32_t i = 0; i < f->arity; i++) {
    fprintf(out, ", double %%arg%u", i);
  }
  fputs(") {\nentry:\n", out);
  char runtime_text[64];
  const char *runtime = runtime_operand(out, calls, runtime_id, 0, runtime_text);
  if (leaf) {
    fprintf(out,
            "  %%leaf = call i32 @zx_ir_scalar_leaf(ptr %%parent, i32 %s, i32 1)\n"
            "  %%fast = icmp ne i32 %%leaf, 0\n"
            "  br i1 %%fast, label %%leaf_body, label %%managed\nleaf_body:\n",
            runtime);
    if (leaf_lines > 512) {
      fprintf(out,
              "  %%leaf_value = call double @zx_region_%u_leaf_native("
              "i32 4096, ptr null, ptr null",
              id);
      for (uint32_t k = 0; k < f->arity; k++) {
        fprintf(out, ", double %%arg%u", k);
      }
      fputs(")\n  ret double %leaf_value\n", out);
    } else {
      fwrite(leaf_text, 1, leaf_size, out);
    }
    fputs("managed:\n", out);
  }
  free(leaf_text);
  if (context_size) {
    fprintf(out, "  %%ctx = alloca i8, i32 %u, align 16\n", context_size);
  } else {
    fputs("  %size = load i32, ptr @zx_ir_context_size\n"
          "  %ctx = alloca i8, i32 %size, align 16\n",
          out);
  }
  fprintf(out,
          "  %%regsp = alloca ptr\n"
          "  %%localsp = alloca ptr\n"
          "  %%args = alloca [%u x %%Value], align 16\n",
          f->arity);
  for (uint32_t i = 0; i < f->arity; i++) {
    fprintf(out,
            "  %%ap%u = getelementptr %%Value, ptr %%args, i32 %u\n"
            "  %%av%u = insertvalue %%Value {i32 %u, double 0.0}, double "
            "%%arg%u, 1\n"
            "  store %%Value %%av%u, ptr %%ap%u\n",
            i, i, i, ZX_NUMBER, i, i, i);
  }
  fprintf(out,
          "  call void @zx_ir_scalar_enter(ptr %%parent, ptr %%ctx, ptr %%closure, "
          "ptr %%regsp, ptr %%localsp, ptr %%args, i32 %s)\n"
          "  %%regs = load ptr, ptr %%regsp\n"
          "  %%locals = load ptr, ptr %%localsp\n"
          "  %%slot = call i32 @fn_zx_%u(ptr %%ctx, ptr %%regs, ptr %%args, "
          "ptr %%locals, i32 %u)\n"
          "  %%result = getelementptr %%Value, ptr %%regs, i32 %%slot\n"
          "  call void @zx_ir_scalar_leave(ptr %%ctx, ptr %%result)\n"
          "  %%value = load %%Value, ptr %%result\n",
          runtime, id, f->arity);
  fputs(numeric ? "  %scalar = extractvalue %Value %value, 1\n  ret double "
                  "%scalar\n}\n"
                : "  ret %Value %value\n}\n",
        out);
}

static int scalar_call(Emitter *e, const ZxInstruction *op, uint32_t pc) {
  if (!e->calls || op->op != ZX_OP_CALL) {
    return 0;
  }
  const uint32_t *a = op->args;
  uint32_t target = get_fact(e, a[1]).target;
  if (!target || !e->calls->scalar[target - 1]) {
    return 0;
  }
  const ZxFunction *callee = e->calls->program->functions + target - 1;
  if (op->count != callee->arity + 2) {
    return 0;
  }
  flush_line(e);
  /* Args with a proven number fact need no check. A proven non-number can
   * never pass the scalar body's number-typed parameters, so only the
   * ordinary call remains for it. An unknown fact instead goes through a
   * run-time tag check; a mismatch takes the ordinary call, whose full
   * semantics include the callee's own type errors. */
  uint32_t checked = 0;
  for (uint32_t j = 0; j < callee->arity; j++) {
    RegFact fact = get_fact(e, a[j + 2]);
    if (fact.known && fact.tag != ZX_NUMBER) {
      return 0;
    }
    if (!fact.known) {
      checked |= 1u << j;
    }
  }
  if (e->byte_store) {
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  /* Match the semantic CALL safepoint before reading its live operands. */
  fputs("  call void @zx_ir_poll(ptr %ctx)\n", e->out);
  address(e, pc, "callee", a[1]);
  char runtime_text[64];
  const char *runtime = runtime_operand(
      e->out, e->calls,
      e->calls->runtime_ids ? e->calls->runtime_ids[target - 1] : target - 1, pc * 3,
      runtime_text);
  fprintf(e->out,
          "  %%target%u = call i32 @zx_closure_is(ptr %%callee%u, i32 %s)\n"
          "  %%valid%u = icmp ne i32 %%target%u, 0\n",
          pc, pc, runtime, pc, pc);
  char predicate[32];
  snprintf(predicate, sizeof predicate, "%%valid%u", pc);
  for (uint32_t j = 0; j < callee->arity; j++) {
    char name[32];
    snprintf(name, sizeof name, "from%u_", pc);
    address(e, j, name, a[j + 2]);
  }
  for (uint32_t j = 0; j < callee->arity; j++) {
    if (!(checked & (1u << j))) {
      continue;
    }
    fprintf(e->out,
            "  %%tn%u_%u = load i32, ptr %%from%u_%u\n"
            "  %%tt%u_%u = icmp eq i32 %%tn%u_%u, %u\n",
            pc, j, pc, j, pc, j, pc, j, ZX_NUMBER);
    fprintf(e->out, "  %%ok%u_%u = and i1 %s, %%tt%u_%u\n", pc, j, predicate, pc, j);
    snprintf(predicate, sizeof predicate, "%%ok%u_%u", pc, j);
  }
  fprintf(e->out, "  br i1 %s, label %%scalar%u, label %%ordinary%u\nscalar%u:\n",
          predicate, pc, pc, pc);
  for (uint32_t j = 0; j < callee->arity; j++) {
    fprintf(e->out,
            "  %%ca%u_%u = getelementptr %%Value, ptr %%from%u_%u, i32 0, i32 1\n"
            "  %%cv%u_%u = load double, ptr %%ca%u_%u\n",
            pc, j, pc, j, pc, j, pc, j);
  }
  int numeric = e->calls->number_result[target - 1];
  fprintf(e->out, "  %%call%u = call %s @scalar_zx_%u(ptr %%ctx, ptr %%callee%u", pc,
          numeric ? "double" : "%Value", target - 1, pc);
  for (uint32_t j = 0; j < callee->arity; j++) {
    fprintf(e->out, ", double %%cv%u_%u", pc, j);
  }
  fputs(")\n", e->out);
  address(e, pc, "d", a[0]);
  if (numeric) {
    fprintf(
        e->out,
        "  %%boxed%u = insertvalue %%Value {i32 %u, double 0.0}, double %%call%u, 1\n"
        "  store %%Value %%boxed%u, ptr %%d%u\n",
        pc, ZX_NUMBER, pc, pc, pc);
  } else {
    fprintf(e->out, "  store %%Value %%call%u, ptr %%d%u\n", pc, pc);
  }
  fprintf(e->out, "  br label %%called%u\nordinary%u:\n", pc, pc);
  operation(e, op);
  fprintf(e->out, "  br label %%called%u\ncalled%u:\n", pc, pc);
  clear_fact(e, a[0]);
  return 1;
}

/* ---------- typed native functions ---------- */

/* A decoded function whose every value is a bool, integer or float compiles
 * to one native function with typed parameters and result. Each register
 * holds one LLVM slot per type stored into it; a verified graph never reads a
 * slot before the matching write, and LLVM promotes the slots to SSA. Direct
 * calls between such functions are native calls. The executor's call depth
 * limit and error messages are preserved; nothing here allocates or polls. */
static const char *typed_ir(uint32_t type) {
  switch (type) {
  case ZX01_BOOL:
    return "i1";
  case ZX01_I32:
    return "i32";
  case ZX01_I64:
    return "i64";
  case ZX01_F32:
    return "float";
  case ZX01_F64:
    return "double";
  default:
    return "void";
  }
}

/* Whether a typed body can read and write a module's global. */
static int typed_global(const ZxProgram *p, uint32_t module, uint32_t slot) {
  const ZxModule *m = &p->modules[module];
  return m->types && m->types[slot] != ZX01_BOOL && zx01_scalar(m->types[slot]);
}

static int typed_operation(const ZxProgram *p, const ZxFunction *f, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  switch (op->op) {
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_ARGUMENT:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_ARGUMENT:
  case ZX_OP_MOVE:
  case ZX_OP_I32:
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
  case ZX_OP_TYPED_CONVERT:
  case ZX_OP_TYPED_SELECT:
  case ZX_OP_UNARY:
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
  case ZX_OP_LINE:
  case ZX_OP_CLEAR:
  case ZX_OP_UNDEFINED:
  case ZX_OP_NATIVE: /* These three only with the types of typed_calls.h. */
  case ZX_OP_CALL:
  case ZX_OP_TYPED_UNBOX:
    return 1;
  case ZX_OP_ARITH:
    return op->args[1] <= 4 || (op->args[1] >= 6 && op->args[1] <= 11);
  case ZX_OP_TYPED_LOAD: /* A function value as well. */
    return 1;
  case ZX_OP_TYPED_STORE:
    return op->args[0] != ZX_STORE_VALUE;
  case ZX_OP_TYPED_MEMORY:
    return op->args[1] != ZX_MEMORY_TEXT && op->args[1] != ZX_MEMORY_DATA &&
           op->args[1] != ZX_MEMORY_UTF8 && op->args[1] != ZX_MEMORY_TEXT_BYTES &&
           op->args[1] != ZX_MEMORY_ARRAY && op->args[1] != ZX_MEMORY_BYTES &&
           op->args[1] != ZX_MEMORY_UNITS && op->args[1] != ZX_MEMORY_UNIT_DATA &&
           op->args[1] != ZX_MEMORY_TREE_DATA && op->args[1] != ZX_MEMORY_TREE &&
           op->args[1] < ZX_MEMORY_OPERATIONS;
  case ZX_OP_DIRECT:
    return p->functions[op->args[1]].types ||
           scalar_target(p->functions + op->args[1], op->count - 2);
  case ZX_OP_GLOBAL_GET:
    return typed_global(p, op->args[1], op->args[2]);
  case ZX_OP_GLOBAL_SET:
    return typed_global(p, op->args[0], op->args[1]);
  default:
    return 0;
  }
}

/* Every decoded scalar function whose operations all have a typed form. It can call
   any function with scalar parameters and a scalar result, also one without a typed
   body, so a rare call into the managed runtime does not slow down its loops. */
static unsigned char *typed_functions(const ZxProgram *p,
                                      const unsigned char *selected) {
  unsigned char *typed = calloc(p->function_count ? p->function_count : 1, 1);
  if (!typed) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *f = p->functions + i;
    host_types(p, p->functions + i);
    typed[i] = f->types && f->arity <= 64 && (!selected || selected[i]);
    for (uint32_t pc = 0; typed[i] && pc < f->length; pc++) {
      typed[i] = (unsigned char)typed_operation(p, f, pc);
    }
  }
  return typed;
}

/* Growable in-memory text for an emitted body. Bodies are formatted before
 * the entry block is known, and open_memstream does not exist on Windows, so
 * the typed emitter formats into this buffer on every host. */
typedef struct {
  char *text;
  size_t used, size;
} TypedText;

static void typed_printf(TypedText *out, const char *format, ...) {
  va_list args, again;
  va_start(args, format);
  va_copy(again, args);
  int needed = vsnprintf(NULL, 0, format, args);
  va_end(args);
  if (needed < 0) {
    zx_error("cannot format emitted text");
  }
  if (out->used + (size_t)needed + 1 > out->size) {
    size_t size = out->size ? out->size * 2 : 256;
    char *grown;
    while (size < out->used + (size_t)needed + 1) {
      size *= 2;
    }
    grown = realloc(out->text, size);
    if (!grown) {
      zx_error("out of memory");
    }
    out->text = grown;
    out->size = size;
  }
  vsnprintf(out->text + out->used, (size_t)needed + 1, format, again);
  va_end(again);
  out->used += (size_t)needed;
}

static void typed_puts(TypedText *out, const char *text) {
  typed_printf(out, "%s", text);
}

/* Register slots are private to the typed frame. Keep stores for successors,
 * but reuse the last SSA value within a straight-line block. */
typedef struct {
  uint32_t block, type, value;
} TypedValue;

typedef struct WideValue WideValue;

typedef struct {
  TypedText *out;
  const ZxFunction *f;
  const ZxProgram *p;
  const NativeCalls *calls;
  unsigned char *slots; /* bit per type for each register */
  TypedValue *values;
  uint32_t *only;  /* See typed_definitions. */
  WideValue *wide; /* See wide_math.h. */
  uint32_t wide_count;
  int leaf;
  uint32_t block; /* First instruction plus one. Zero disables forwarding. */
  uint32_t pc, next, line, id;
} TypedEmitter;

/* Call a typed body from a managed one. Its helper reads the arguments from the
 * caller's registers, so the callee needs no frame of its own. */
static int typed_call(Emitter *e, const ZxInstruction *op) {
  const uint32_t *a = op->args;
  if (!e->calls || !e->calls->typed || !e->calls->typed[a[1]] ||
      op->count != e->calls->program->functions[a[1]].arity + 2) {
    return 0;
  }
  if (e->byte_store) {
    fputs("  store ptr null, ptr %borrow\n", e->out);
  }
  runtime_runs(e);
  const uint32_t *wire = frame_operands(e, op)->args;
  fprintf(e->out, "  call void @typed_zx_%u(ptr %%ctx, ptr %%regs", a[1]);
  for (uint32_t k = 0; k < op->count; k++) {
    if (k != 1) {
      fprintf(e->out, ", i32 %u", wire[k]);
    }
  }
  fputs(")\n", e->out);
  clear_fact(e, a[0]);
  return 1;
}

/* The one instruction that writes each register, plus one, or 0. */
static uint32_t *typed_definitions(const ZxFunction *f) {
  uint32_t *only = calloc(f->registers ? f->registers : 1, sizeof *only);
  if (!only) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (!op->count || op->op == ZX_OP_TYPED_STORE || op->op == ZX_OP_GLOBAL_SET ||
        op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH || op->op == ZX_OP_RETURN ||
        op->op == ZX_OP_CLEAR || op->op == ZX_OP_UNDEFINED ||
        op->args[0] >= f->registers) {
      continue;
    }
    uint32_t *entry = only + op->args[0];
    *entry = *entry ? UINT32_MAX : pc + 1;
  }
  for (uint32_t i = 0; i < f->registers; i++) {
    only[i] = only[i] == UINT32_MAX ? 0 : only[i];
  }
  return only;
}

/* Whether a constant is the only value of a register, and its bits. */
static int typed_known(const TypedEmitter *t, uint32_t reg, uint32_t type,
                       uint64_t *bits) {
  uint32_t at = t->only[reg];
  const ZxInstruction *op = at ? t->f->code + at - 1 : NULL;
  if (op && op->op == ZX_OP_TYPED_CONST && op->args[1] == type) {
    *bits = (uint64_t)op->args[2] | ((uint64_t)op->args[3] << 32);
    return 1;
  }
  if (!op || op->op != ZX_OP_NUMBER || (type != ZX01_I32 && type != ZX01_F64)) {
    return 0;
  }
  *bits = (uint64_t)op->args[1] | ((uint64_t)op->args[2] << 32);
  if (type == ZX01_I32) {
    double value;
    memcpy(&value, bits, sizeof value);
    *bits = (uint32_t)value;
  }
  return 1;
}

#include "unlikely.h"
#include "wide_math.h"

/* The size of the stack frame at a register, or 0. */
static uint32_t typed_frame_size(const TypedEmitter *t, uint32_t reg) {
  uint32_t at = t->only[reg];
  const ZxInstruction *op = at ? t->f->code + at - 1 : NULL;
  uint64_t bytes;
  return op && op->op == ZX_OP_TYPED_MEMORY && op->args[1] == ZX_MEMORY_ENTER &&
                 typed_known(t, op->args[2], ZX01_I32, &bytes)
             ? (uint32_t)bytes
             : 0;
}

/* zx_ir_typed_calls allows 1 KiB of stack for a call. A function with many
 * registers counts as several calls. */
static uint32_t typed_call_weight(const ZxFunction *f) {
  uint32_t weight = 1 + f->registers / 100;
  return weight < 4096 ? weight : 4096;
}

/* A function that calls no other keeps a frame of constant size in the room below the
 * running stack. It moves no pointer and only checks that there is a stack. */
static int typed_leaf(const TypedEmitter *t) {
  const ZxFunction *f = t->f;
  int frames = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_DIRECT || op->op == ZX_OP_CALL) {
      return 0;
    }
    if (op->op == ZX_OP_TYPED_MEMORY && op->args[1] == ZX_MEMORY_ENTER) {
      uint64_t bytes;
      if (frames++ || !typed_known(t, op->args[2], ZX01_I32, &bytes) ||
          bytes > ZX_MEMORY_RED - 16) {
        return 0;
      }
    }
  }
  return typed_call_weight(f) <= 1;
}

static uint32_t typed_load(TypedEmitter *t, uint32_t reg, uint32_t type) {
  uint64_t bits;
  if (type != ZX01_BOOL && typed_known(t, reg, type, &bits)) {
    /* Reading the constant itself lets LLVM fold it, also in a region that keeps its
       registers in memory. */
    uint32_t v = t->next++;
    typed_printf(t->out,
                 type == ZX01_I32   ? "  %%t%u = add i32 0, %llu\n"
                 : type == ZX01_F32 ? "  %%t%u = bitcast i32 %llu to float\n"
                 : type == ZX01_I64 ? "  %%t%u = add i64 0, %llu\n"
                                    : "  %%t%u = bitcast i64 %llu to double\n",
                 v, (unsigned long long)bits);
    if (type == ZX01_I64 || type == ZX01_I32) {
      wide_note(t, v, (WideValue){.kind = WIDE_CONST, .k = bits});
    }
    return v;
  }
  TypedValue *known = t->values + reg;
  if (t->block && known->block == t->block && known->type == type) {
    return known->value;
  }
  uint32_t v = t->next++;
  t->slots[reg] |= (unsigned char)(1u << type);
  typed_printf(t->out, "  %%t%u = load %s, ptr %%r%u_%u\n", v, typed_ir(type), reg,
               type);
  *known = (TypedValue){t->block, type, v};
  return v;
}

static void typed_store(TypedEmitter *t, uint32_t reg, uint32_t type, uint32_t v) {
  t->values[reg] = (TypedValue){t->block, type, v};
  t->slots[reg] |= (unsigned char)(1u << type);
  typed_printf(t->out, "  store %s %%t%u, ptr %%r%u_%u\n", typed_ir(type), v, reg,
               type);
}

static uint32_t typed_temp(TypedEmitter *t) {
  return t->next++;
}

/* LLVM spells float and double constants by their exact double value. */
static void typed_constant(TypedEmitter *t, uint32_t reg, uint32_t type,
                           uint64_t bits) {
  /* A reused register can still supply a fixed byte count in this block. */
  if (type == ZX01_I32 && !t->only[reg] && t->block) {
    uint32_t v = typed_temp(t);
    typed_printf(t->out, "  %%t%u = add i32 0, %u\n", v, (uint32_t)bits);
    wide_note(t, v, (WideValue){.kind = WIDE_CONST, .k = (uint32_t)bits});
    typed_store(t, reg, type, v);
    return;
  }
  t->values[reg].block = 0;
  t->slots[reg] |= (unsigned char)(1u << type);
  typed_printf(t->out, "  store %s ", typed_ir(type));
  if (type == ZX01_F32 || type == ZX01_F64) {
    double value;
    if (type == ZX01_F32) {
      uint32_t word = (uint32_t)bits;
      float single;
      memcpy(&single, &word, sizeof single);
      value = single;
    } else {
      memcpy(&value, &bits, sizeof value);
    }
    uint64_t exact;
    memcpy(&exact, &value, sizeof exact);
    typed_printf(t->out, "0x%016" PRIX64, exact);
  } else if (type == ZX01_BOOL) {
    typed_puts(t->out, bits ? "true" : "false");
  } else {
    typed_printf(t->out, "%" PRIu64,
                 type == ZX01_I32 ? (uint64_t)(uint32_t)bits : bits);
  }
  typed_printf(t->out, ", ptr %%r%u_%u\n", reg, type);
}

/* The runtime number of the function that traps, so an error names it. A leaf
 * copy of a managed body runs under its caller's record and has none. */
static void typed_identity(TypedText *out, const NativeCalls *calls, uint32_t id,
                           uint32_t reference, char text[32]) {
  if (!calls || calls->leaf) {
    snprintf(text, 32, "-1");
  } else if (calls->unit_bindings) {
    typed_printf(out, "  %%t%u = load i32, ptr @zx_runtime_id_%u\n", reference, id);
    snprintf(text, 32, "%%t%u", reference);
  } else {
    snprintf(text, 32, "%u", calls->runtime_ids ? calls->runtime_ids[id] : id);
  }
}

static void typed_trap(TypedEmitter *t, uint32_t condition, uint32_t code) {
  char id[32];
  uint32_t reference = typed_temp(t);
  typed_printf(t->out,
               "  br i1 %%t%u, label %%trap%u_%u, label %%ok%u_%u\ntrap%u_%u:\n",
               condition, t->pc, code, t->pc, code, t->pc, code);
  typed_identity(t->out, t->calls, t->id, reference, id);
  typed_printf(t->out,
               "  call void @zx_ir_typed_failure(ptr %%mem, ptr %%trace, i32 %u, i32 "
               "%u, i32 %s)\n"
               "  unreachable\nok%u_%u:\n",
               code, t->line, id, t->pc, code);
}

/* The value of a register as the 64-bit word that crosses to the runtime. */
static uint32_t typed_word_of(TypedEmitter *t, uint32_t reg, uint32_t type) {
  uint32_t v = typed_load(t, reg, type);
  if (type == ZX01_F32 || type == ZX01_F64) {
    uint32_t bits = typed_temp(t);
    typed_printf(t->out, "  %%t%u = bitcast %s %%t%u to %s\n", bits, typed_ir(type), v,
                 type == ZX01_F32 ? "i32" : "i64");
    v = bits;
  }
  if (type != ZX01_I64 && type != ZX01_F64) {
    uint32_t wide = typed_temp(t);
    typed_printf(t->out, "  %%t%u = zext %s %%t%u to i64\n", wide,
                 type == ZX01_BOOL ? "i1" : "i32", v);
    v = wide;
  }
  return v;
}

/* Call TARGET through the runtime, which gives this function a frame, boxes the
 * arguments and unboxes the result. */
static void typed_bridge_call(TypedEmitter *t, const char *target,
                              const uint32_t *words, uint32_t count, uint32_t result,
                              uint32_t to) {
  char caller[32];
  typed_identity(t->out, t->calls, t->id, typed_temp(t), caller);
  uint32_t v = typed_temp(t);
  typed_printf(
      t->out,
      "  %%t%u = call i64 (ptr, i32, i32, i32, ...) @zx_ir_typed_call(ptr %%mem, "
      "i32 %s, i32 %s, i32 %u",
      v, target, caller, t->line);
  for (uint32_t k = 0; k < count; k++) {
    typed_printf(t->out, ", i64 %%t%u", words[k]);
  }
  typed_puts(t->out, ")\n");
  if (!result) {
    return;
  }
  if (result != ZX01_I64 && result != ZX01_F64) {
    uint32_t low = typed_temp(t);
    typed_printf(t->out, "  %%t%u = trunc i64 %%t%u to %s\n", low, v,
                 result == ZX01_BOOL ? "i1" : "i32");
    v = low;
  }
  if (result == ZX01_F32 || result == ZX01_F64) {
    uint32_t number = typed_temp(t);
    typed_printf(t->out, "  %%t%u = bitcast %s %%t%u to %s\n", number,
                 result == ZX01_F32 ? "i32" : "i64", v, typed_ir(result));
    v = number;
  }
  typed_store(t, to, result, v);
}

/* Call a function without a typed body. */
static void typed_bridge(TypedEmitter *t, const uint32_t *a) {
  const ZxFunction *callee = t->p->functions + a[1];
  uint32_t words[64];
  for (uint32_t k = 0; k < callee->arity; k++) {
    words[k] = typed_word_of(t, a[k + 2], scalar_type(callee, k));
  }
  char target[32];
  typed_identity(t->out, t->calls, a[1], typed_temp(t), target);
  typed_bridge_call(t, target, words, callee->arity, scalar_type(callee, callee->arity),
                    a[0]);
}

/* Call a native function by its name, or the function value at an address. */
static void typed_host_call(TypedEmitter *t) {
  const ZxInstruction *op = t->f->code + t->pc;
  const uint32_t *a = op->args;
  uint32_t call = host_call(t->f, t->pc), words[1 + ZX_HOST_ARGUMENTS];
  words[0] = typed_word_of(t, a[1], ZX01_I32);
  for (uint32_t k = 2; k < op->count; k++) {
    words[k - 1] = typed_word_of(t, a[k], host_argument_type(call, k - 2));
  }
  char target[32];
  snprintf(target, sizeof target, "%u", call);
  typed_bridge_call(t, target, words, op->count - 1, host_wanted_type(call & 3), a[0]);
}

/* The number of the name of a native function. Those of a separately compiled unit are
 * in a table of its bindings, see typed_names. */
static void typed_native_name(TypedEmitter *t, const uint32_t *a) {
  if (!t->calls || !t->calls->unit_bindings) {
    typed_constant(t, a[0], ZX01_I32, a[1]);
    return;
  }
  uint32_t v = typed_temp(t), at = 0;
  for (uint32_t pc = 0; pc < t->pc; pc++) {
    at += t->f->code[pc].op == ZX_OP_NATIVE;
  }
  typed_printf(t->out,
               "  %%t%u = load i32, ptr getelementptr (i32, ptr @natives%u, i32 %u)\n",
               v, t->id, at);
  typed_store(t, a[0], ZX01_I32, v);
}

static void typed_names(FILE *out, const ZxFunction *f, uint32_t id,
                        const NativeCalls *calls) {
  uint32_t count = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    count += f->code[pc].op == ZX_OP_NATIVE;
  }
  if (!count || !calls || !calls->unit_bindings) {
    return;
  }
  fprintf(out, "@natives%u = external hidden constant [%u x i32]\n", id, count);
  fprintf(calls->unit_bindings, "@natives%u = hidden constant [%u x i32] [", id, count);
  for (uint32_t pc = 0, k = 0; pc < f->length; pc++) {
    if (f->code[pc].op == ZX_OP_NATIVE) {
      fprintf(calls->unit_bindings, "%si32 %u", k++ ? "," : "", f->code[pc].args[1]);
    }
  }
  fputs("]\n", calls->unit_bindings);
}

/* Integer division traps on zero. The minimum value divided by minus one
   yields that minimum with a zero remainder, as in the executor. */
static uint32_t typed_divide(TypedEmitter *t, uint32_t type, uint32_t op, uint32_t x,
                             uint32_t y) {
  const char *ir = typed_ir(type);
  uint32_t zero = typed_temp(t);
  typed_printf(t->out, "  %%t%u = icmp eq %s %%t%u, 0\n", zero, ir, y);
  typed_trap(t, zero, type == ZX01_I64 ? 2 : 1);
  uint32_t result = typed_temp(t);
  int sign = op == ZX01_SDIV || op == ZX01_SREM;
  int divide = op == ZX01_SDIV || op == ZX01_UDIV;
  if (type == ZX01_I32 && divide) {
    typed_printf(t->out, "  %%t%u = call i32 @zx_div32(i32 %%t%u, i32 %%t%u, i1 %s)\n",
                 result, x, y, sign ? "true" : "false");
    return result;
  }
  uint32_t wide = result;
  if (type == ZX01_I32) {
    uint32_t a = typed_temp(t), b = typed_temp(t);
    typed_printf(t->out,
                 "  %%t%u = %cext i32 %%t%u to i64\n"
                 "  %%t%u = %cext i32 %%t%u to i64\n",
                 a, sign ? 's' : 'z', x, b, sign ? 's' : 'z', y);
    x = a;
    y = b;
    wide = typed_temp(t);
  }
  typed_printf(t->out,
               "  %%t%u = call i64 @zx_%cdivrem64(i64 %%t%u, i64 %%t%u, i1 %s)\n", wide,
               sign ? 's' : 'u', x, y, divide ? "true" : "false");
  if (type == ZX01_I32) {
    typed_printf(t->out, "  %%t%u = trunc i64 %%t%u to i32\n", result, wide);
  }
  return result;
}

static uint32_t typed_integer_op(TypedEmitter *t, uint32_t type, uint32_t op,
                                 uint32_t x, uint32_t y) {
  const char *ir = typed_ir(type);
  uint32_t result = typed_temp(t);
  switch (op) {
  case ZX01_SDIV:
  case ZX01_UDIV:
  case ZX01_SREM:
  case ZX01_UREM:
    t->next--;
    return typed_divide(t, type, op, x, y);
  case ZX01_NEG:
    typed_printf(t->out, "  %%t%u = sub %s 0, %%t%u\n", result, ir, x);
    return result;
  case ZX01_SHL:
  case ZX01_LSHR:
  case ZX01_ASHR: {
    uint32_t count = typed_temp(t);
    typed_printf(t->out, "  %%t%u = and %s %%t%u, %u\n", count, ir, y,
                 type == ZX01_I64 ? 63 : 31);
    result = typed_temp(t);
    typed_printf(t->out, "  %%t%u = %s %s %%t%u, %%t%u\n", result,
                 op == ZX01_SHL    ? "shl"
                 : op == ZX01_LSHR ? "lshr"
                                   : "ashr",
                 ir, x, count);
    return result;
  }
  default: {
    const char *name = op == ZX01_ADD    ? "add"
                       : op == ZX01_SUB  ? "sub"
                       : op == ZX01_MUL  ? "mul"
                       : op == ZX01_BAND ? "and"
                       : op == ZX01_BOR  ? "or"
                       : op == ZX01_XOR  ? "xor"
                                         : NULL;
    if (!name) {
      zx_error("unknown typed integer operation");
    }
    typed_printf(t->out, "  %%t%u = %s %s %%t%u, %%t%u\n", result, name, ir, x, y);
    return result;
  }
  }
}

static uint32_t typed_float_op(TypedEmitter *t, uint32_t type, uint32_t op, uint32_t x,
                               uint32_t y) {
  const char *ir = typed_ir(type);
  uint32_t result = typed_temp(t);
  if (op == ZX01_NEG) {
    typed_printf(t->out, "  %%t%u = fneg %s %%t%u\n", result, ir, x);
    return result;
  }
  if (ZX01_FLOAT_UNARY(op)) {
    typed_printf(t->out, "  %%t%u = call %s @%s.%s(%s %%t%u)\n", result, ir,
                 float_function(op), type == ZX01_F32 ? "f32" : "f64", ir, x);
    return result;
  }
  if (op == ZX01_FREM) {
    /* Binary32 inputs widen exactly and their remainder is representable in
       binary32. Share the same reduction with the numeric and loop bodies. */
    if (type == ZX01_F32) {
      uint32_t a = typed_temp(t), b = typed_temp(t), r = typed_temp(t);
      typed_printf(t->out,
                   "  %%t%u = fpext float %%t%u to double\n"
                   "  %%t%u = fpext float %%t%u to double\n"
                   "  %%t%u = call double @zx_remainder(double %%t%u, double %%t%u)\n"
                   "  %%t%u = fptrunc double %%t%u to float\n",
                   a, x, b, y, r, a, b, result, r);
    } else {
      typed_printf(t->out,
                   "  %%t%u = call double @zx_remainder(double %%t%u, double %%t%u)\n",
                   result, x, y);
    }
    return result;
  }
  const char *name = op == ZX01_ADD   ? "fadd"
                     : op == ZX01_SUB ? "fsub"
                     : op == ZX01_MUL ? "fmul"
                                      : "fdiv";
  typed_printf(t->out, "  %%t%u = %s %s %%t%u, %%t%u\n", result, name, ir, x, y);
  return result;
}

static uint32_t typed_compare(TypedEmitter *t, uint32_t type, uint32_t predicate,
                              uint32_t x, uint32_t y) {
  static const char *const integer[] = {"eq",  "ne",  "slt", "sle", "sgt",
                                        "sge", "ult", "ule", "ugt", "uge"};
  static const char *const floating[] = {"olt", "ole", "ogt", "oge"};
  uint32_t result = typed_temp(t);
  if (type == ZX01_F32 || type == ZX01_F64) {
    const char *name = predicate == 0   ? "oeq"
                       : predicate == 1 ? "une"
                                        : floating[predicate - 10];
    typed_printf(t->out, "  %%t%u = fcmp %s %s %%t%u, %%t%u\n", result, name,
                 typed_ir(type), x, y);
  } else {
    typed_printf(t->out, "  %%t%u = icmp %s %s %%t%u, %%t%u\n", result,
                 integer[predicate], typed_ir(type), x, y);
  }
  return result;
}

/* Truncate toward zero and trap unless the result is representable. */
static uint32_t typed_float_integer(TypedEmitter *t, uint32_t from, uint32_t x,
                                    uint32_t to, int is_signed, uint32_t code) {
  uint32_t wide = x;
  if (from == ZX01_F32) {
    wide = typed_temp(t);
    typed_printf(t->out, "  %%t%u = fpext float %%t%u to double\n", wide, x);
  }
  /* fptosi/fptoui already truncate. Fractions down to (min - 1) are valid.
   * For i64 the next double below INT64_MIN is already out of range. */
  const char *predicate = is_signed && to == ZX01_I64 ? "oge" : "ogt";
  const char *minimum = !is_signed       ? "-1.0"
                        : to == ZX01_I64 ? "0xC3E0000000000000"
                                         : "-2147483649.0";
  const char *high = to == ZX01_I64
                         ? (is_signed ? "0x43E0000000000000" : "0x43F0000000000000")
                         : (is_signed ? "0x41E0000000000000" : "0x41F0000000000000");
  uint32_t above = typed_temp(t), below = typed_temp(t), valid = typed_temp(t),
           invalid = typed_temp(t), result = typed_temp(t);
  typed_printf(
      t->out,
      "  %%t%u = fcmp %s double %%t%u, %s\n  %%t%u = fcmp olt double %%t%u, %s\n"
      "  %%t%u = and i1 %%t%u, %%t%u\n  %%t%u = xor i1 %%t%u, true\n",
      above, predicate, wide, minimum, below, wide, high, valid, above, below, invalid,
      valid);
  typed_trap(t, invalid, code);
  if (to == ZX01_I64) {
    typed_printf(t->out, "  %%t%u = call i64 @zx_number_wide(double %%t%u, i1 %s)\n",
                 result, wide, is_signed ? "true" : "false");
  } else {
    typed_printf(t->out, "  %%t%u = %s double %%t%u to i32\n", result,
                 is_signed ? "fptosi" : "fptoui", wide);
  }
  return result;
}

static uint32_t typed_convert(TypedEmitter *t, uint32_t mode, uint32_t from,
                              uint32_t to, uint32_t x, uint32_t code) {
  if (mode == 5 || mode == 6) {
    return typed_float_integer(t, from, x, to, mode == 5, code);
  }
  if (mode == 10) {
    uint32_t wide = x;
    if (from == ZX01_F32) {
      wide = typed_temp(t);
      typed_printf(t->out, "  %%t%u = fpext float %%t%u to double\n", wide, x);
    }
    uint32_t word = typed_temp(t);
    typed_printf(t->out, "  %%t%u = call i32 @zx_ir_word(double %%t%u)\n", word, wide);
    return word;
  }
  static const char *const casts[] = {"trunc", "sext", "zext",  "sitofp",  "uitofp",
                                      "",      "",     "fpext", "fptrunc", "bitcast"};
  uint32_t result = typed_temp(t);
  if (from == ZX01_I64 && (mode == 3 || mode == 4)) {
    typed_printf(t->out, "  %%t%u = call %s @zx_%swide_%s(i64 %%t%u)\n", result,
                 typed_ir(to), mode == 3 ? "" : "u",
                 to == ZX01_F32 ? "float" : "number", x);
    return result;
  }
  typed_printf(t->out, "  %%t%u = %s %s %%t%u to %s\n", result, casts[mode],
               typed_ir(from), x, typed_ir(to));
  if (from == ZX01_I32 && to == ZX01_I64 && wide_value(t, x)->kind == WIDE_CONST) {
    uint32_t word = (uint32_t)wide_value(t, x)->k;
    wide_note(t, result,
              (WideValue){.kind = WIDE_CONST,
                          .k = mode == 1 ? (uint64_t)(int64_t)(int32_t)word : word});
  }
  return result;
}

/* An address is an unsigned offset from the memory's current base. The
   base is reread after any call that may grow the memory; the TBAA tags let
   LLVM keep it across ordinary loads and stores of C data. */
static uint32_t typed_pointer(TypedEmitter *t, uint32_t address) {
  uint32_t base = typed_temp(t), offset = typed_temp(t), pointer = typed_temp(t);
  typed_printf(
      t->out,
      "  %%t%u = load ptr, ptr %%mem, !tbaa !2\n  %%t%u = zext i32 %%t%u to i64\n"
      "  %%t%u = getelementptr i8, ptr %%t%u, i64 %%t%u\n",
      base, offset, address, pointer, base, offset);
  return pointer;
}

/* A field of the running shadow stack: 1 is its pointer and 2 its limit. */
static uint32_t typed_stack(TypedEmitter *t, uint32_t field, uint32_t *pointer) {
  uint32_t value = typed_temp(t);
  *pointer = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = getelementptr {ptr, i32, i32}, ptr %%mem, i32 0, i32 %u\n"
               "  %%t%u = load i32, ptr %%t%u, !tbaa !16\n",
               *pointer, field, value, *pointer);
  return value;
}

static uint32_t typed_frame_bytes(TypedEmitter *t, uint32_t bytes) {
  uint32_t sum = typed_temp(t), frame = typed_temp(t);
  typed_printf(t->out, "  %%t%u = add i32 %%t%u, 15\n  %%t%u = and i32 %%t%u, -16\n",
               sum, bytes, frame, sum);
  return frame;
}

/* Bound inline expansion for fixed-size guest frames and aggregate returns. */
static uint32_t typed_inline_bytes(const TypedEmitter *t, uint32_t bytes) {
  const WideValue *v = wide_value(t, bytes);
  return v->kind == WIDE_CONST && v->k > 0 && v->k <= 256 ? (uint32_t)v->k : 0;
}

static void typed_set_bytes(TypedEmitter *t, uint32_t target, uint32_t bytes,
                            uint32_t byte, int clear) {
  uint32_t count = typed_inline_bytes(t, bytes);
  if (count) {
    if (clear) {
      typed_printf(t->out,
                   "  store <%u x i8> zeroinitializer, ptr %%t%u, align 1, !tbaa !4\n",
                   count, target);
    } else {
      /* LLVM can merge partial fills with the preceding 16-byte aligned
       * frame clear into a libc memset. Keep those stores distinct. */
      const char *qualifier = count >= 16 && (count & 15) ? "volatile " : "";
      uint32_t first = typed_temp(t), fill = typed_temp(t);
      typed_printf(t->out,
                   "  %%t%u = insertelement <%u x i8> poison, i8 %%t%u, i32 0\n"
                   "  %%t%u = shufflevector <%u x i8> %%t%u, <%u x i8> poison, <%u x "
                   "i32> zeroinitializer\n"
                   "  store %s<%u x i8> %%t%u, ptr %%t%u, align 1, !tbaa !4\n",
                   first, count, byte, fill, count, first, count, count, qualifier,
                   count, fill, target);
    }
  } else {
    char value[32] = "0";
    if (!clear) {
      snprintf(value, sizeof value, "%%t%u", byte);
    }
    uint32_t wide = typed_temp(t);
    typed_printf(t->out,
                 "  %%t%u = zext i32 %%t%u to i64\n"
                 "  call void @llvm.memset.p0.i64(ptr %%t%u, i8 %s, i64 %%t%u, i1 "
                 "false), !tbaa !4\n",
                 wide, bytes, target, value, wide);
  }
}

/* zx_memory_stack_enter for a frame that fits. The runtime makes a missing stack and
 * reports a full one. */
static uint32_t typed_enter(TypedEmitter *t, uint32_t bytes) {
  uint32_t frame = typed_frame_bytes(t, bytes), pointer, unused;
  if (t->leaf) {
    uint32_t running = typed_stack(t, 1, &pointer), below = typed_temp(t);
    uint32_t missing = typed_temp(t), made = typed_temp(t), own = typed_temp(t);
    typed_printf(
        t->out,
        "  %%t%u = sub i32 %%t%u, %%t%u\n  %%t%u = icmp ne i32 %%t%u, 0\n"
        "  br i1 %%t%u, label %%enter%u, label %%stack%u, !prof !8\nstack%u:\n"
        "  %%t%u = call i32 @zx_ir_memory(ptr %%mem, i32 %d, i32 %%t%u, i32 0, i32 0)\n"
        "  call i32 @zx_ir_memory(ptr %%mem, i32 %d, i32 %%t%u, i32 0, i32 0)\n"
        "  br label %%entered%u\nenter%u:\n  br label %%entered%u\nentered%u:\n"
        "  %%t%u = phi i32 [ %%t%u, %%enter%u ], [ %%t%u, %%stack%u ]\n",
        below, running, frame, missing, running, missing, missing, missing, missing,
        made, ZX_MEMORY_ENTER, bytes, ZX_MEMORY_LEAVE, bytes, missing, missing, missing,
        missing, own, below, missing, made, missing);
    typed_set_bytes(t, typed_pointer(t, own), bytes, 0, 1);
    return own;
  }
  uint32_t top = typed_stack(t, 1, &pointer), limit = typed_stack(t, 2, &unused);
  uint32_t room = typed_temp(t), fits = typed_temp(t), made = typed_temp(t);
  uint32_t below = typed_temp(t), result = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = sub i32 %%t%u, %%t%u\n  %%t%u = icmp ult i32 %%t%u, %%t%u\n"
               "  br i1 %%t%u, label %%enter%u, label %%stack%u, !prof !8\nstack%u:\n"
               "  %%t%u = call i32 @zx_ir_memory(ptr %%mem, i32 %d, i32 %%t%u, i32 0, "
               "i32 0)\n  br label %%entered%u\nenter%u:\n",
               room, top, limit, fits, frame, room, fits, fits, fits, fits, made,
               ZX_MEMORY_ENTER, bytes, fits, fits);
  typed_printf(t->out,
               "  %%t%u = sub i32 %%t%u, %%t%u\n  store i32 %%t%u, ptr %%t%u, !tbaa "
               "!16\n",
               below, top, frame, below, pointer);
  typed_set_bytes(t, typed_pointer(t, below), bytes, 0, 1);
  typed_printf(t->out,
               "  br label %%entered%u\nentered%u:\n"
               "  %%t%u = phi i32 [ %%t%u, %%enter%u ], [ %%t%u, %%stack%u ]\n",
               fits, fits, result, below, fits, made, fits);
  return result;
}

static void typed_leave(TypedEmitter *t, uint32_t bytes) {
  if (t->leaf) {
    return;
  }
  uint32_t frame = typed_frame_bytes(t, bytes), pointer,
           top = typed_stack(t, 1, &pointer);
  uint32_t above = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = add i32 %%t%u, %%t%u\n  store i32 %%t%u, ptr %%t%u, !tbaa "
               "!16\n",
               above, top, frame, above, pointer);
}

/* Starts a block for a constant length of at most LIMIT bytes, which LLVM settles.
 * Any other length goes to the runtime. */
static uint32_t typed_short(TypedEmitter *t, uint32_t bytes, uint32_t limit) {
  uint32_t known = typed_temp(t), few = typed_temp(t), both = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = call i1 @llvm.is.constant.i32(i32 %%t%u)\n"
               "  %%t%u = icmp ule i32 %%t%u, %u\n  %%t%u = and i1 %%t%u, %%t%u\n"
               "  br i1 %%t%u, label %%short%u, label %%long%u\nshort%u:\n",
               known, bytes, few, bytes, limit, both, known, few, both, both, both,
               both);
  return both;
}

/* Loads a field of the runtime's memory that only changes when the memory grows. */
static uint32_t typed_memory_field(TypedEmitter *t, uint32_t field, const char *type) {
  uint32_t at = typed_temp(t), value = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = getelementptr {ptr, i32, i32, i32, i32, ptr}, ptr %%mem, i32 "
               "0, i32 %u\n  %%t%u = load %s, ptr %%t%u, !tbaa !2\n",
               at, field, value, type, at);
  return value;
}

static void typed_move(TypedEmitter *t, uint32_t to, uint32_t from, uint32_t bytes) {
  uint32_t target = typed_pointer(t, to), source = typed_pointer(t, from);
  uint32_t count = typed_inline_bytes(t, bytes);
  if (count) {
    /* Snapshot all bytes before writing, including for overlapping offsets. */
    uint32_t data = typed_temp(t);
    typed_printf(t->out,
                 "  %%t%u = load <%u x i8>, ptr %%t%u, align 1, !tbaa !4\n"
                 "  store <%u x i8> %%t%u, ptr %%t%u, align 1, !tbaa !4\n",
                 data, count, source, count, data, target);
    return;
  }
  uint32_t wide = typed_temp(t);
  typed_printf(
      t->out,
      "  %%t%u = zext i32 %%t%u to i64\n"
      "  call void @llvm.memmove.p0.p0.i64(ptr %%t%u, ptr %%t%u, i64 %%t%u, i1 "
      "false), !tbaa !4\n",
      wide, bytes, target, source, wide);
}

/* Bytes that span two grains at most. Two flags tell that no dynamic value is in them.
 */
static void typed_copy(TypedEmitter *t, uint32_t to, uint32_t from, uint32_t bytes,
                       int own) {
  if (own) {
    typed_move(t, to, from, bytes);
    return;
  }
  uint32_t label = typed_short(t, bytes, ZX_MEMORY_GRAIN);
  uint32_t size = typed_memory_field(t, 4, "i32"), end = typed_temp(t);
  uint32_t starts = typed_temp(t), ends = typed_temp(t), inside = typed_temp(t);
  uint32_t index[2] = {from, end}, flag[2];
  typed_printf(t->out,
               "  %%t%u = add i32 %%t%u, %%t%u\n  %%t%u = icmp ult i32 %%t%u, %%t%u\n"
               "  %%t%u = icmp ult i32 %%t%u, %%t%u\n  %%t%u = and i1 %%t%u, %%t%u\n"
               "  br i1 %%t%u, label %%inside%u, label %%long%u, !prof !8\ninside%u:\n",
               end, from, bytes, starts, from, size, ends, end, size, inside, starts,
               ends, inside, label, label, label);
  uint32_t grains = typed_memory_field(t, 5, "ptr");
  for (int i = 0; i < 2; i++) {
    uint32_t grain = typed_temp(t), offset = typed_temp(t), pointer = typed_temp(t);
    flag[i] = typed_temp(t);
    typed_printf(t->out,
                 "  %%t%u = lshr i32 %%t%u, %d\n  %%t%u = zext i32 %%t%u to i64\n"
                 "  %%t%u = getelementptr i8, ptr %%t%u, i64 %%t%u\n"
                 "  %%t%u = load i8, ptr %%t%u, !tbaa !16\n",
                 grain, index[i], ZX_MEMORY_GRAIN_BITS, offset, grain, pointer, grains,
                 offset, flag[i], pointer);
  }
  uint32_t either = typed_temp(t), plain = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = or i8 %%t%u, %%t%u\n  %%t%u = icmp eq i8 %%t%u, 0\n"
               "  br i1 %%t%u, label %%plain%u, label %%long%u, !prof !8\nplain%u:\n",
               either, flag[0], flag[1], plain, either, plain, label, label, label);
  typed_move(t, to, from, bytes);
  typed_printf(t->out,
               "  br label %%copied%u\nlong%u:\n"
               "  call void @zx_ir_memory_copy(ptr %%mem, i32 %%t%u, i32 %%t%u, i32 "
               "%%t%u)\n  br label %%copied%u\ncopied%u:\n",
               label, label, to, from, bytes, label, label);
}

static void typed_fill(TypedEmitter *t, uint32_t to, uint32_t byte, uint32_t bytes) {
  uint32_t label = typed_short(t, bytes, 4096);
  uint32_t low = typed_temp(t), target = typed_pointer(t, to);
  typed_printf(t->out, "  %%t%u = trunc i32 %%t%u to i8\n", low, byte);
  typed_set_bytes(t, target, bytes, low, 0);
  typed_printf(t->out,
               "  br label %%filled%u\nlong%u:\n"
               "  call i32 @zx_ir_memory(ptr %%mem, i32 %d, i32 %%t%u, i32 %%t%u, i32 "
               "%%t%u)\n  br label %%filled%u\nfilled%u:\n",
               label, label, ZX_MEMORY_FILL, to, byte, bytes, label, label);
}

/* The address of the value of a module slot. The runtime owning %mem keeps
   its module table fixed while code runs. */
static uint32_t typed_slot(TypedEmitter *t, uint32_t module, uint32_t slot) {
  /* zx_ir_typed_memory made the table of each module's slots. Both addresses resolve
   * per target; no host offsets or strides reach the IR. */
  uint32_t field_at = typed_temp(t), table = typed_temp(t), entry = typed_temp(t);
  uint32_t globals = typed_temp(t), at = typed_temp(t);
  char module_text[32];
  snprintf(module_text, sizeof module_text, "%u", module);
  if (t->calls && t->calls->unit_bindings) {
    uint32_t reference = typed_temp(t);
    typed_printf(t->out, "  %%t%u = load i32, ptr @zx_module_id_%u\n", reference,
                 module);
    snprintf(module_text, sizeof module_text, "%%t%u", reference);
  }
  typed_printf(
      t->out,
      "  %%t%u = getelementptr {ptr, i32, i32, i32, i32, ptr, ptr}, ptr %%mem, "
      "i32 0, i32 6\n"
      "  %%t%u = load ptr, ptr %%t%u, !tbaa !2, !invariant.load !17\n"
      "  %%t%u = getelementptr ptr, ptr %%t%u, i32 %s\n"
      "  %%t%u = load ptr, ptr %%t%u, !tbaa !2, !invariant.load !17\n"
      "  %%t%u = getelementptr %%Value, ptr %%t%u, i32 %u, i32 1\n",
      field_at, table, field_at, entry, table, module_text, globals, entry, at, globals,
      slot);
  return at;
}

static uint32_t typed_load_memory(TypedEmitter *t, uint32_t kind, uint32_t address) {
  static const char *const stored[] = {"i8",  "i8",    "i16",    "i16", "i32",
                                       "i64", "float", "double", "i32"};
  uint32_t pointer = typed_pointer(t, address), raw = typed_temp(t);
  typed_printf(t->out, "  %%t%u = load %s, ptr %%t%u, align 1, !tbaa !4\n", raw,
               stored[kind], pointer);
  if (kind > ZX_LOAD_S16) {
    return raw;
  }
  uint32_t value = typed_temp(t);
  typed_printf(t->out, "  %%t%u = %s %s %%t%u to i32\n", value,
               kind == ZX_LOAD_U8 || kind == ZX_LOAD_U16 ? "zext" : "sext",
               stored[kind], raw);
  return value;
}

static void typed_store_memory(TypedEmitter *t, uint32_t kind, uint32_t address,
                               uint32_t value) {
  static const char *const stored[] = {"i8",    "i16",    "i32", "i64",
                                       "float", "double", "i64"};
  uint32_t pointer = typed_pointer(t, address), raw = value;
  if (kind == ZX_STORE_I8 || kind == ZX_STORE_I16 || kind == ZX_STORE_POINTER) {
    raw = typed_temp(t);
    typed_printf(t->out, "  %%t%u = %s i32 %%t%u to %s\n", raw,
                 kind == ZX_STORE_POINTER ? "zext" : "trunc", value, stored[kind]);
  }
  typed_printf(t->out, "  store %s %%t%u, ptr %%t%u, align 1, !tbaa !4\n", stored[kind],
               raw, pointer);
}

/* A large typed invocation owns one shared, unboxed slot frame. Region calls
 * neither enter guest frames nor increase guest depth. Each used typed slot
 * occupies one aligned eight-byte word; argument snapshots and the result have
 * private words so writes to registers never replace the original arguments. */
enum {
  NATIVE_REGION_LINES = 8192,
  /* LLVM keeps the slots of a whole typed body in machine registers. */
  TYPED_REGION_LINES = 100000,
  TYPED_REGION_OPS = 128
};

typedef struct {
  uint32_t *end;
  uint32_t count;
} NativeRegions;

static unsigned region_bits(uint32_t count) {
  return count <= 256 ? 8 : count <= 65536 ? 16 : 32;
}

/* Count the text actually emitted for each operation, reserving one GEP for
 * every typed-slot reference (an upper bound on distinct slots), three lines
 * for entry/exit labels, and every argument snapshot in each helper. The
 * maximum operation count also bounds each helper's entry switch. */
static NativeRegions native_regions(const ZxFunction *f, const char *text,
                                    const size_t *offsets, uint32_t arity,
                                    size_t limit) {
  NativeRegions result = {0};
  size_t base = 24 + 2 * (size_t)arity, used = base, total = base;
  uint32_t start = 0;
  result.end = calloc((size_t)f->length + 1, sizeof *result.end);
  if (!result.end) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    if (offsets[pc] > offsets[pc + 1]) {
      zx_error("invalid native sizing offsets");
    }
    size_t cost = 3;
    for (size_t at = offsets[pc]; at < offsets[pc + 1]; at++) {
      cost += text[at] == '\n';
      cost += text[at] == '%' && text[at + 1] == 'r' && text[at + 2] >= '0' &&
              text[at + 2] <= '9';
    }
    if (pc > start &&
        (used + cost > NATIVE_REGION_LINES || pc - start == TYPED_REGION_OPS)) {
      result.end[start] = pc;
      result.count++;
      start = pc;
      used = base;
    }
    used += cost;
    total += cost;
  }
  result.end[start] = f->length;
  result.count++;
  if (total <= limit) {
    free(result.end);
    result.end = NULL;
  }
  return result;
}

/* Compact unsigned pc-to-region indices keep dispatcher code constant and
 * need one relocation per helper, instead of one pointer relocation per pc. */
static void region_table(FILE *out, const ZxFunction *f, uint32_t id,
                         const NativeRegions *plan, const char *suffix) {
  unsigned bits = region_bits(plan->count);
  fprintf(out, "@zx_region_%u_%smap = private constant [%u x i%u] [\n", id, suffix,
          f->length, bits);
  uint32_t region = 0;
  for (uint32_t start = 0; start < f->length; start = plan->end[start], region++) {
    for (uint32_t pc = start; pc < plan->end[start]; pc++) {
      fprintf(out, "  i%u %u%s\n", bits, region, pc + 1 == f->length ? "" : ",");
    }
  }
  fprintf(out, "]\n@zx_region_%u_%stable = private constant [%u x ptr] [\n", id, suffix,
          plan->count);
  for (uint32_t start = 0; start < f->length; start = plan->end[start]) {
    fprintf(out, "  ptr @zx_region_%u_%s%u%s\n", id, suffix, start,
            plan->end[start] == f->length ? "" : ",");
  }
  fputs("]\n", out);
}

static void region_target(FILE *out, const ZxFunction *f, uint32_t id,
                          const NativeRegions *plan, const char *suffix) {
  unsigned bits = region_bits(plan->count);
  fprintf(out,
          "  %%map_index = getelementptr [%u x i%u], "
          "ptr @zx_region_%u_%smap, i32 0, i32 %%pc\n",
          f->length, bits, id, suffix);
  if (bits == 32) {
    fputs("  %region = load i32, ptr %map_index\n", out);
  } else {
    fprintf(out,
            "  %%narrow_region = load i%u, ptr %%map_index\n"
            "  %%region = zext i%u %%narrow_region to i32\n",
            bits, bits);
  }
  fprintf(out,
          "  %%target = getelementptr [%u x ptr], "
          "ptr @zx_region_%u_%stable, i32 0, i32 %%region\n",
          plan->count, id, suffix);
  fputs("  %helper = load ptr, ptr %target\n", out);
}

static void typed_region_end(TypedText *out, const ZxFunction *f, uint32_t start,
                             uint32_t end, int terminated) {
  if (!terminated) {
    typed_printf(out, "  br label %%L%u\n", end);
  }
  uint32_t targets[TYPED_REGION_OPS + 1], count = 0;
  targets[count++] = end;
  for (uint32_t pc = start; pc < end; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      targets[count++] = op->args[op->op == ZX_OP_BRANCH];
    }
  }
  for (uint32_t k = 0; k < count; k++) {
    uint32_t pc = targets[k];
    if (pc >= start && pc < end) {
      continue;
    }
    int duplicate = 0;
    for (uint32_t j = 0; j < k; j++) {
      duplicate |= targets[j] == pc;
    }
    if (duplicate) {
      continue;
    }
    typed_printf(out, "L%u:\n", pc);
    if (pc == f->length) {
      typed_puts(out, "  call void @zx_ir_missing_return()\n  unreachable\n");
    } else {
      typed_printf(out, "  ret i32 %u\n", pc);
    }
  }
}

static size_t typed_frame_slots(const ZxFunction *f, const unsigned char *slots,
                                size_t *offsets) {
  size_t count = 0;
  for (uint32_t reg = 0; reg < f->registers; reg++) {
    for (uint32_t type = 0; type < 8; type++) {
      if (slots[reg] & (1u << type)) {
        offsets[(size_t)reg * 8 + type] = count++;
      }
    }
  }
  return count;
}

static void typed_site(FILE *out) {
  fputs("  %site = alloca {ptr, i32, i32}\n"
        "  %site_id = getelementptr {ptr, i32, i32}, ptr %site, i32 0, i32 1\n"
        "  %site_line = getelementptr {ptr, i32, i32}, ptr %site, i32 0, i32 2\n",
        out);
}

static void typed_regions(FILE *out, const ZxFunction *f, uint32_t id,
                          const TypedText *body, const size_t *boundaries,
                          const size_t *offsets, size_t slot_count,
                          const unsigned char *label, const NativeRegions *plan) {
  size_t frame_count = slot_count + f->arity + 1;
  unsigned char *used = calloc(f->registers ? f->registers : 1, 1);
  if (!used) {
    zx_error("out of memory");
  }
  for (uint32_t start = 0; start < f->length; start = plan->end[start]) {
    uint32_t end = plan->end[start];
    fprintf(out,
            "define internal i32 @zx_region_%u_typed_%u(i32 %%left, "
            "ptr %%mem, ptr %%trace, ptr %%frame, i32 %%pc) noinline {\nentry:\n",
            id, start);
    typed_site(out);
    memset(used, 0, f->registers);
    /* Only the slot names referenced in this bounded fragment need GEPs.
     * Scanning our own generated text avoids a regions x registers table. */
    for (size_t at = boundaries[start]; at < boundaries[end]; at++) {
      if (body->text[at] == '%' && body->text[at + 1] == 'r' &&
          body->text[at + 2] >= '0' && body->text[at + 2] <= '9') {
        char *next;
        unsigned long reg = strtoul(body->text + at + 2, &next, 10);
        if (*next != '_' || reg >= f->registers || next[1] < '0' || next[1] > '7') {
          zx_error("invalid typed region slot");
        }
        used[reg] |= (unsigned char)(1u << (next[1] - '0'));
      }
    }
    for (uint32_t reg = 0; reg < f->registers; reg++) {
      for (uint32_t type = 0; type < 8; type++) {
        if (used[reg] & (1u << type)) {
          fprintf(out,
                  "  %%r%u_%u = getelementptr [%zu x i64], ptr %%frame, "
                  "i32 0, i32 %zu\n",
                  reg, type, frame_count, offsets[(size_t)reg * 8 + type]);
        }
      }
    }
    for (uint32_t k = 0; k < f->arity; k++) {
      fprintf(out,
              "  %%arg%u = getelementptr [%zu x i64], ptr %%frame, "
              "i32 0, i32 %zu\n  %%a%u = load %s, ptr %%arg%u\n",
              k, frame_count, slot_count + k, k, typed_ir(f->types[k]), k);
    }
    fprintf(out,
            "  %%typed_result = getelementptr [%zu x i64], ptr %%frame, "
            "i32 0, i32 %zu\n  switch i32 %%pc, label %%invalid [\n",
            frame_count, slot_count + f->arity);
    for (uint32_t pc = start; pc < end; pc++) {
      if (label[pc]) {
        fprintf(out, "    i32 %u, label %%L%u\n", pc, pc);
      }
    }
    fputs("  ]\ninvalid:\n  unreachable\n", out);
    fwrite(body->text + boundaries[start], 1, boundaries[end] - boundaries[start], out);
    fputs("}\n", out);
  }
  free(used);
}

static void typed_dispatch(FILE *out, const ZxFunction *f, uint32_t id,
                           const NativeRegions *plan) {
  fputs("  br label %dispatch\ndispatch:\n"
        "  %pc = phi i32 [0, %L0], [%next, %dispatch]\n",
        out);
  region_target(out, f, id, plan, "typed_");
  fputs("  %next = call i32 %helper(i32 %left, ptr %mem, ptr %trace, ptr %frame, i32 "
        "%pc)\n"
        "  %returned = icmp eq i32 %next, -1\n"
        "  br i1 %returned, label %return, label %dispatch\nreturn:\n",
        out);
  uint32_t result = f->types[f->arity];
  if (result) {
    fprintf(out, "  %%value = load %s, ptr %%typed_result\n  ret %s %%value\n",
            typed_ir(result), typed_ir(result));
  } else {
    fputs("  ret void\n", out);
  }
}

/* Y, the second operand of the comparison of doubles at PC, ready to be compared. */
static uint32_t typed_end(TypedEmitter *t, const unsigned char *label, uint32_t pc,
                          uint32_t y) {
  const uint32_t *a = t->f->code[pc].args;
  int typed = t->f->code[pc].op == ZX_OP_TYPED_COMPARE;
  uint32_t k = typed && a[2] >= 10 ? a[2] - 2 : typed ? a[2] + 6 : a[1];
  double p, q;
  int left = end_literal(t->f, label, pc, a[typed ? 3 : 2], &p);
  int right = end_literal(t->f, label, pc, a[typed ? 4 : 3], &q);
  if (!end_needs_fence(k, left ? &p : NULL, right ? &q : NULL)) {
    return y;
  }
  uint32_t end = typed_temp(t);
  typed_printf(t->out,
               "  %%t%u = call double @llvm.arithmetic.fence.f64(double %%t%u)\n", end,
               y);
  return end;
}

/* See typed_loops.h. */
typedef struct TypedLoops TypedLoops;
static TypedLoops *typed_loops(const ZxFunction *f, uint32_t id,
                               const NativeCalls *calls);
static void typed_loop(TypedLoops *t, TypedEmitter *e, uint32_t head,
                       unsigned char *label);
static int typed_loops_finish(TypedLoops *l, FILE *out);

static void typed_body_planned(FILE *out, const ZxProgram *p, const ZxFunction *f,
                               uint32_t id, const NativeCalls *calls,
                               const NativeRegions *plan) {
  const unsigned char *types = f->types, *results = f->types + f->arity + 1;
  uint32_t result_type = types[f->arity];
  unsigned char *label = calloc((size_t)f->length + 1, 1);
  unsigned char *slots = calloc(f->registers ? f->registers : 1, 1);
  if (!label || !slots) {
    zx_error("out of memory");
  }
  int calls_host = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      label[op->args[op->op == ZX_OP_BRANCH]] = 1;
      label[pc + 1] = 1;
    }
    if (op->op == ZX_OP_RETURN) {
      label[pc + 1] = 1;
    }
    calls_host |= op->op == ZX_OP_CALL;
  }
  int regions = plan && plan->end;
  size_t *boundaries = calloc((size_t)f->length + 1, sizeof *boundaries);
  size_t *offsets =
      regions ? calloc(f->registers ? f->registers : 1, 8 * sizeof *offsets) : NULL;
  if (!boundaries || (regions && !offsets)) {
    zx_error("out of memory");
  }
  if (regions) {
    for (uint32_t pc = 0; pc < f->length; pc = plan->end[pc]) {
      label[pc] = 1;
    }
  }
  unsigned char *returns = NULL;
  if (calls && calls->unlikely && calls->unlikely->signal_count) {
    returns = malloc((size_t)f->length + 1);
    if (!returns) {
      zx_error("out of memory");
    }
    quiet_returns(calls->unlikely, f, returns);
  }
  /* Emit the body to memory first: the entry block declares every slot. */
  TypedText body = {.text = NULL, .used = 0, .size = 0};
  TypedEmitter t = {
      .out = &body, .f = f, .p = p, .calls = calls, .slots = slots, .id = id};
  t.only = typed_definitions(f);
  t.leaf = !regions && typed_leaf(&t);
  t.values = calloc(f->registers ? f->registers : 1, sizeof *t.values);
  if (!t.values) {
    zx_error("out of memory");
  }
  t.block = 1;
  TypedLoops *loops = plan || calls_host ? NULL : typed_loops(f, id, calls);
  int terminated = 0;
  uint32_t region_start = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    const uint32_t *a = op->args;
    uint32_t type = results[pc];
    if (regions && (pc == 0 || pc == plan->end[region_start])) {
      if (pc) {
        typed_region_end(&body, f, region_start, pc, terminated);
      }
      region_start = pc;
      boundaries[pc] = body.used;
      terminated = 1;
    } else if (!regions) {
      boundaries[pc] = body.used;
    }
    t.pc = pc;
    if (label[pc]) {
      /* The entry code opens the first block of an undivided body, which can be a loop
         head. LLVM takes a second label of one name and compiles wrong code. */
      if (pc || regions) {
        if (!terminated) {
          typed_printf(&body, "  br label %%L%u\n", pc);
        }
        typed_printf(&body, "L%u:\n", pc);
      }
      if (loops) {
        /* Fast loop exits restore registers on separate control-flow paths. */
        t.block = 0;
        typed_loop(loops, &t, pc, label);
      }
      t.block = pc + 1;
    }
    terminated = 0;
    if (f->code_lines && f->code_lines[pc]) {
      t.line = f->code_lines[pc];
    }
    switch (op->op) {
    case ZX_OP_LINE:
      t.line = a[0];
      break;
    case ZX_OP_CLEAR:
    case ZX_OP_UNDEFINED:
      break;
    case ZX_OP_NATIVE:
      typed_native_name(&t, a);
      break;
    case ZX_OP_CALL:
      typed_host_call(&t);
      break;
    case ZX_OP_TYPED_UNBOX:
      typed_store(&t, a[0], a[1], typed_load(&t, a[2], a[1]));
      break;
    case ZX_OP_NUMBER: {
      uint64_t bits = (uint64_t)a[1] | ((uint64_t)a[2] << 32);
      if (type == ZX01_I32) {
        double value;
        memcpy(&value, &bits, sizeof value);
        bits = (uint32_t)value;
      } else if (type != ZX01_F64) {
        zx_error("untyped native constant");
      }
      typed_constant(&t, a[0], type, bits);
      break;
    }
    case ZX_OP_BOOLEAN:
      typed_constant(&t, a[0], ZX01_BOOL, a[1]);
      break;
    case ZX_OP_TYPED_CONST:
      typed_constant(&t, a[0], a[1], (uint64_t)a[2] | ((uint64_t)a[3] << 32));
      break;
    case ZX_OP_ARGUMENT:
    case ZX_OP_I32_ARGUMENT:
    case ZX_OP_TYPED_ARGUMENT:
      t.values[a[0]].block = 0;
      t.slots[a[0]] |= (unsigned char)(1u << types[a[1]]);
      typed_printf(&body, "  store %s %%a%u, ptr %%r%u_%u\n", typed_ir(types[a[1]]),
                   a[1], a[0], types[a[1]]);
      break;
    case ZX_OP_MOVE:
      if (!type) {
        zx_error("untyped native move");
      }
      typed_store(&t, a[0], type, typed_load(&t, a[1], type));
      break;
    case ZX_OP_I32: {
      uint32_t x =
          typed_load(&t, a[3], a[1] == ZX01_CONVERT && a[2] >= 5 ? ZX01_F64 : ZX01_I32);
      uint32_t v;
      if (a[1] == ZX01_CONVERT) {
        v = a[2] >= 5 ? typed_convert(&t, a[2], ZX01_F64, ZX01_I32, x, 3)
                      : typed_convert(&t, a[2], ZX01_I32, ZX01_F64, x, 3);
      } else if (a[1] == ZX01_COMPARE) {
        v = typed_compare(&t, ZX01_I32, a[2], x, typed_load(&t, a[4], ZX01_I32));
      } else {
        uint32_t y = a[1] == ZX01_NEG ? x : typed_load(&t, a[4], ZX01_I32);
        v = typed_integer_op(&t, ZX01_I32, a[1], x, y);
      }
      typed_store(&t, a[0], type, v);
      break;
    }
    case ZX_OP_TYPED: {
      uint32_t x = typed_load(&t, a[3], a[1]);
      uint32_t y =
          a[2] == ZX01_NEG || ZX01_FLOAT_UNARY(a[2]) ? x : typed_load(&t, a[4], a[1]);
      uint32_t v;
      uint64_t offset;
      if (a[1] == ZX01_I32 && a[2] == ZX01_ADD && typed_frame_size(&t, a[3]) &&
          typed_known(&t, a[4], ZX01_I32, &offset) &&
          offset <= typed_frame_size(&t, a[3])) {
        /* An address inside a frame does not wrap. */
        v = typed_temp(&t);
        typed_printf(&body, "  %%t%u = add nuw i32 %%t%u, %%t%u\n", v, x, y);
      } else {
        v = a[1] == ZX01_F32 || a[1] == ZX01_F64
                ? typed_float_op(&t, a[1], a[2], x, y)
                : typed_integer_op(&t, a[1], a[2], x, y);
        if (a[1] == ZX01_I64) {
          v = wide_operation(&t, a[2], x, y, v);
        }
      }
      typed_store(&t, a[0], a[1], v);
      break;
    }
    case ZX_OP_TYPED_COMPARE: {
      uint32_t x = typed_load(&t, a[3], a[1]), y = typed_load(&t, a[4], a[1]);
      if (a[1] == ZX01_F64) {
        y = typed_end(&t, label, pc, y);
      }
      typed_store(&t, a[0], ZX01_BOOL, typed_compare(&t, a[1], a[2], x, y));
      break;
    }
    case ZX_OP_TYPED_CONVERT: {
      uint32_t x = typed_load(&t, a[4], a[2]);
      typed_store(&t, a[0], a[3], typed_convert(&t, a[1], a[2], a[3], x, 4));
      break;
    }
    case ZX_OP_TYPED_SELECT: {
      uint32_t c = typed_load(&t, a[1], ZX01_BOOL);
      uint32_t x = typed_load(&t, a[2], type), y = typed_load(&t, a[3], type);
      uint32_t v = typed_temp(&t);
      typed_printf(&body, "  %%t%u = select i1 %%t%u, %s %%t%u, %s %%t%u\n", v, c,
                   typed_ir(type), x, typed_ir(type), y);
      typed_store(&t, a[0], type, v);
      break;
    }
    case ZX_OP_ARITH: {
      uint32_t x = typed_load(&t, a[2], ZX01_F64), y = typed_load(&t, a[3], ZX01_F64);
      if (a[1] <= 4) {
        static const uint32_t ops[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV,
                                       ZX01_FREM};
        typed_store(&t, a[0], ZX01_F64, typed_float_op(&t, ZX01_F64, ops[a[1]], x, y));
      } else {
        static const uint32_t predicates[] = {0, 1, 10, 11, 12, 13};
        y = typed_end(&t, label, pc, y);
        typed_store(&t, a[0], ZX01_BOOL,
                    typed_compare(&t, ZX01_F64, predicates[a[1] - 6], x, y));
      }
      break;
    }
    case ZX_OP_UNARY: {
      /* Selector 2 is the numeric identity: an f64 move. */
      uint32_t operand = a[1] == 1 || a[1] == 2 ? ZX01_F64 : ZX01_BOOL;
      uint32_t x = typed_load(&t, a[2], operand), v = x;
      if (a[1] == 1) {
        v = typed_temp(&t);
        typed_printf(&body, "  %%t%u = fneg double %%t%u\n", v, x);
      } else if (a[1] != 2) {
        v = typed_temp(&t);
        typed_printf(&body, "  %%t%u = xor i1 %%t%u, true\n", v, x);
      }
      typed_store(&t, a[0], operand, v);
      break;
    }
    case ZX_OP_GLOBAL_GET: {
      /* A scalar function reads only typed slots, kept as Numbers or i64 words. */
      uint32_t slot = typed_slot(&t, a[1], a[2]);
      uint32_t raw = typed_temp(&t);
      const char *stored = type == ZX01_I64 ? "i64" : "double";
      typed_printf(&body, "  %%t%u = load %s, ptr %%t%u, !tbaa !6\n", raw, stored,
                   slot);
      uint32_t v = raw;
      if (type == ZX01_I32 || type == ZX01_F32) {
        v = typed_temp(&t);
        typed_printf(&body, "  %%t%u = %s double %%t%u to %s\n", v,
                     type == ZX01_I32 ? "fptoui" : "fptrunc", raw, typed_ir(type));
      } else if (type != ZX01_I64 && type != ZX01_F64) {
        zx_error("unsupported typed global");
      }
      typed_store(&t, a[0], type, v);
      break;
    }
    case ZX_OP_GLOBAL_SET: {
      const ZxModule *module = &p->modules[a[0]];
      uint32_t slot_type = module->types ? module->types[a[1]] : ZX01_DYN;
      uint32_t value = typed_load(&t, a[2], slot_type), raw = value;
      const char *stored = slot_type == ZX01_I64 ? "i64" : "double";
      if (slot_type == ZX01_I32 || slot_type == ZX01_F32) {
        raw = typed_temp(&t);
        typed_printf(&body, "  %%t%u = %s %s %%t%u to double\n", raw,
                     slot_type == ZX01_I32 ? "uitofp" : "fpext", typed_ir(slot_type),
                     value);
      } else if (slot_type != ZX01_I64 && slot_type != ZX01_F64) {
        zx_error("unsupported typed global");
      }
      /* The loader gave the slot the tag of its type, and no store changes it. */
      typed_printf(&body, "  store %s %%t%u, ptr %%t%u, !tbaa !6\n", stored, raw,
                   typed_slot(&t, a[0], a[1]));
      break;
    }
    case ZX_OP_TYPED_LOAD:
      if (a[1] == ZX_LOAD_VALUE) {
        /* A function: the call that follows reads it at this address. */
        typed_store(&t, a[0], ZX01_I32, typed_load(&t, a[2], ZX01_I32));
        break;
      }
      typed_store(&t, a[0], zx01_load_type(a[1]),
                  typed_load_memory(&t, a[1], typed_load(&t, a[2], ZX01_I32)));
      break;
    case ZX_OP_TYPED_STORE: {
      uint32_t address = typed_load(&t, a[1], ZX01_I32);
      typed_store_memory(&t, a[0], address,
                         typed_load(&t, a[2], zx01_store_type(a[0])));
      break;
    }
    case ZX_OP_TYPED_MEMORY: {
      if (a[1] == ZX_MEMORY_ENTER) {
        typed_store(&t, a[0], ZX01_I32,
                    typed_enter(&t, typed_load(&t, a[2], ZX01_I32)));
        break;
      }
      if (a[1] == ZX_MEMORY_LEAVE) {
        typed_leave(&t, typed_load(&t, a[2], ZX01_I32));
        break;
      }
      if (a[1] == ZX_MEMORY_COPY) {
        uint32_t to = typed_load(&t, a[2], ZX01_I32);
        uint32_t from = typed_load(&t, a[3], ZX01_I32);
        uint32_t bytes = typed_load(&t, a[4], ZX01_I32);
        /* A leaf has cleared its own frame and stored only typed values in it. */
        typed_copy(&t, to, from, bytes, t.leaf && typed_frame_size(&t, a[3]));
        break;
      }
      if (a[1] == ZX_MEMORY_FILL) {
        uint32_t to = typed_load(&t, a[2], ZX01_I32);
        uint32_t byte = typed_load(&t, a[3], ZX01_I32);
        typed_fill(&t, to, byte, typed_load(&t, a[4], ZX01_I32));
        break;
      }
      uint32_t types[3], result, operands[3];
      uint32_t count = zx01_memory_shape(a[1], types, &result);
      for (uint32_t k = 0; k < 3; k++) {
        operands[k] = k < count ? typed_load(&t, a[k + 2], ZX01_I32) : operands[0];
      }
      uint32_t v = typed_temp(&t);
      typed_printf(
          &body,
          "  %%t%u = call i32 @zx_ir_memory(ptr %%mem, i32 %u, i32 %%t%u, i32 %%t%u, "
          "i32 %%t%u)\n",
          v, a[1], operands[0], operands[1], operands[2]);
      if (result) {
        typed_store(&t, a[0], ZX01_I32, v);
      }
      break;
    }
    case ZX_OP_DIRECT: {
      if (!calls->typed[a[1]]) {
        typed_bridge(&t, a);
        break;
      }
      const ZxFunction *callee = p->functions + a[1];
      uint32_t args[64];
      for (uint32_t k = 0; k < callee->arity; k++) {
        args[k] = typed_load(&t, a[k + 2], callee->types[k]);
      }
      /* Keep a single call site per activation. Materialize full runtime frames
       * only on a trap, never on the normal path through a scalar call. */
      if (t.line) {
        char caller[32];
        typed_identity(&body, calls, id, typed_temp(&t), caller);
        typed_printf(&body,
                     "  store ptr %%trace, ptr %%site\n"
                     "  store i32 %s, ptr %%site_id\n"
                     "  store i32 %u, ptr %%site_line\n",
                     caller, t.line);
      }
      uint32_t callee_result = callee->types[callee->arity];
      uint32_t v = typed_temp(&t);
      if (callee_result) {
        typed_printf(&body, "  %%t%u = call %s @zx_t%u(i32 %%left, ptr %%mem", v,
                     typed_ir(callee_result), a[1]);
      } else {
        typed_printf(&body, "  call void @zx_t%u(i32 %%left, ptr %%mem", a[1]);
      }
      typed_puts(&body, t.line ? ", ptr %site" : ", ptr %trace");
      for (uint32_t k = 0; k < callee->arity; k++) {
        typed_printf(&body, ", %s %%t%u", typed_ir(callee->types[k]), args[k]);
      }
      typed_puts(&body, ")\n");
      if (callee_result) {
        typed_store(&t, a[0], callee_result, v);
      }
      break;
    }
    case ZX_OP_JUMP:
      typed_printf(&body, "  br label %%L%u\n", a[0]);
      terminated = 1;
      break;
    case ZX_OP_BRANCH: {
      uint32_t c = typed_load(&t, a[0], ZX01_BOOL);
      const char *weight =
          returns ? branch_weight(calls->unlikely, f, pc, returns) : "";
      typed_printf(&body, "  br i1 %%t%u, label %%L%u, label %%L%u%s\n", c, pc + 1,
                   a[1], weight);
      terminated = 1;
      break;
    }
    case ZX_OP_RETURN:
      if (result_type) {
        uint32_t v = typed_load(&t, a[0], result_type);
        if (regions) {
          typed_printf(&body, "  store %s %%t%u, ptr %%typed_result\n  ret i32 -1\n",
                       typed_ir(result_type), v);
        } else {
          typed_printf(&body, "  ret %s %%t%u\n", typed_ir(result_type), v);
        }
      } else {
        typed_puts(&body, regions ? "  ret i32 -1\n" : "  ret void\n");
      }
      terminated = 1;
      break;
    default:
      zx_error("unsupported typed native instruction");
    }
  }
  free(t.values);
  free(t.wide);
  free(t.only);
  free(returns);
  if (regions) {
    typed_region_end(&body, f, region_start, f->length, terminated);
    boundaries[f->length] = body.used;
  } else {
    boundaries[f->length] = body.used;
    NativeRegions bounded =
        native_regions(f, body.text, boundaries, f->arity, TYPED_REGION_LINES);
    if (bounded.end) {
      typed_loops_finish(loops, NULL);
      free(body.text);
      free(boundaries);
      free(label);
      free(slots);
      typed_body_planned(out, p, f, id, calls, &bounded);
      free(bounded.end);
      return;
    }
  }
  if (!regions && !terminated) {
    typed_puts(&body, "  call void @zx_ir_missing_return()\n  unreachable\n");
  }
  int fast = typed_loops_finish(loops, out);
  fprintf(out, "define %s%s @zx_t%u(i32 %%calls, ptr %%mem, ptr %%trace",
          calls && calls->unit_bindings ? "hidden " : "internal ",
          typed_ir(result_type), id);
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, ", %s %%a%u", typed_ir(types[k]), k);
  }
  /* A short leaf costs less than its call. */
  fputs(t.leaf && f->length <= 100 ? ") alwaysinline {\nentry:\n" : ") {\nentry:\n",
        out);
  if (!regions) {
    typed_site(out);
  }
  size_t slot_count = regions ? typed_frame_slots(f, slots, offsets) : 0;
  if (regions) {
    size_t frame_count = slot_count + f->arity + 1;
    fprintf(out, "  %%frame = alloca [%zu x i64]\n", frame_count);
    for (uint32_t k = 0; k < f->arity; k++) {
      fprintf(out,
              "  %%arg%u = getelementptr [%zu x i64], ptr %%frame, i32 0, i32 %zu\n"
              "  store %s %%a%u, ptr %%arg%u\n",
              k, frame_count, slot_count + k, typed_ir(types[k]), k, k);
    }
    fprintf(
        out,
        "  %%typed_result = getelementptr [%zu x i64], ptr %%frame, i32 0, i32 %zu\n",
        frame_count, slot_count + f->arity);
  } else {
    for (uint32_t reg = 0; reg < f->registers; reg++) {
      for (uint32_t type = 0; type < 8; type++) {
        if (slots[reg] & (1u << type)) {
          fprintf(out, "  %%r%u_%u = alloca %s\n", reg, type, typed_ir(type));
        }
      }
    }
  }
  if (fast) {
    fprintf(out, "  %%fast_frame = alloca [%u x %%Value], align 16\n", f->registers);
  }
  uint32_t first_line = 0;
  for (uint32_t pc = 0; pc < f->length && !first_line; pc++) {
    if (f->code[pc].op == ZX_OP_LINE) {
      first_line = f->code[pc].args[0];
    } else if (f->code_lines) {
      first_line = f->code_lines[pc];
    }
  }
  char identity[32];
  TypedText named = {0};
  typed_identity(&named, calls, id, typed_temp(&t), identity);
  if (t.leaf) {
    fputs("  br label %L0\nL0:\n", out);
  } else {
    fprintf(out,
            "  %%left = sub i32 %%calls, %u\n  %%deep = icmp slt i32 %%left, 0\n"
            "  br i1 %%deep, label %%overflow, label %%L0\noverflow:\n%s"
            "  call void @zx_ir_typed_failure(ptr %%mem, ptr %%trace, i32 0, i32 %u, "
            "i32 %s)\n"
            "  unreachable\nL0:\n",
            typed_call_weight(f), named.text ? named.text : "", first_line, identity);
  }
  free(named.text);
  if (regions) {
    typed_dispatch(out, f, id, plan);
  } else if (body.used) {
    fwrite(body.text, 1, body.used, out);
  }
  fputs("}\n", out);
  if (regions) {
    typed_regions(out, f, id, &body, boundaries, offsets, slot_count, label, plan);
    region_table(out, f, id, plan, "typed_");
  }
  free(boundaries);
  free(offsets);
  free(body.text);
  free(label);
  free(slots);
}

static void typed_body(FILE *out, const ZxProgram *p, const ZxFunction *f, uint32_t id,
                       const NativeCalls *calls) {
  typed_names(out, f, id, calls);
  typed_body_planned(out, p, f, id, calls, NULL);
}

/* A proven pure scalar leaf uses only unboxed f64 slots. Normalize private
 * local aliases to extra registers and reuse bounded typed lowering, without
 * entering guest frames, polling, boxing or changing the original leaf guard.
 * The synthetic invocation has no guest calls or memory operations: depth zero
 * and null memory are private implementation parameters, never guest state. */
static void scalar_leaf_bounded(FILE *out, const ZxFunction *f, uint32_t id,
                                const NativeCalls *calls) {
  if (f->registers > UINT32_MAX - f->locals || f->length > UINT32_MAX - f->arity) {
    zx_error("native leaf size overflow");
  }
  ZxFunction native = *f;
  native.registers += f->locals;
  native.length += f->arity;
  native.code = calloc(native.length, sizeof *native.code);
  native.code_lines = NULL; /* A leaf has no frame to give a line. */
  native.types = malloc((size_t)native.arity + 1 + native.length);
  uint32_t *operands = calloc((size_t)native.length, 2 * sizeof *operands);
  if (!native.code || !native.types || !operands) {
    zx_error("out of memory");
  }
  memset(native.types, ZX01_F64, (size_t)native.arity + 1 + native.length);
  for (uint32_t k = 0; k < f->arity; k++) {
    uint32_t *a = operands + 2 * (size_t)k;
    a[0] = f->registers + k;
    a[1] = k;
    native.code[k] = (ZxInstruction){ZX_OP_ARGUMENT, 2, a};
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    ZxInstruction op = f->code[pc];
    uint32_t *a = operands + 2 * ((size_t)pc + f->arity);
    if (op.op == ZX_OP_ARGUMENT && op.args[1] >= f->arity) {
      op.op = ZX_OP_UNDEFINED;
    } else if (op.op == ZX_OP_LOCAL_GET) {
      a[0] = op.args[0];
      a[1] = f->registers + op.args[1];
      op = (ZxInstruction){ZX_OP_MOVE, 2, a};
    } else if (op.op == ZX_OP_LOCAL_NEW || op.op == ZX_OP_LOCAL_SET) {
      a[0] = f->registers + op.args[0];
      a[1] = op.args[1];
      op = (ZxInstruction){ZX_OP_MOVE, 2, a};
    }
    native.code[pc + f->arity] = op;
  }
  char *text = NULL;
  size_t size = 0;
  FILE *stream = host_tmpfile();
  if (!stream) {
    zx_error("out of memory");
  }
  NativeCalls leaf_calls = {0};
  if (calls) {
    leaf_calls = *calls;
  }
  leaf_calls.unit_bindings = NULL;
  leaf_calls.leaf = 1;
  typed_body(stream, calls ? calls->program : NULL, &native, id, &leaf_calls);
  text = native_read_stream(stream, &size);
  char root[64], helper[64], root_name[64], helper_name[64];
  snprintf(root, sizeof root, "@zx_t%u(", id);
  snprintf(helper, sizeof helper, "@zx_region_%u_typed_", id);
  snprintf(root_name, sizeof root_name, "@zx_region_%u_leaf_native(", id);
  snprintf(helper_name, sizeof helper_name, "@zx_region_%u_leaf_region_", id);
  for (size_t at = 0; at < size;) {
    if (!strncmp(text + at, root, strlen(root))) {
      fputs(root_name, out);
      at += strlen(root);
    } else if (!strncmp(text + at, helper, strlen(helper))) {
      fputs(helper_name, out);
      at += strlen(helper);
    } else {
      fputc(text[at++], out);
    }
  }
  free(text);
  free(operands);
  free(native.types);
  free(native.code);
}

/* Argument %aK from the number %nK that a value holds. */
static void typed_unboxed(FILE *out, uint32_t type, uint32_t k) {
  if (type == ZX01_F32) {
    fprintf(out, "  %%a%u = fptrunc double %%n%u to float\n", k, k);
  } else if (type == ZX01_BOOL) {
    fprintf(out, "  %%a%u = fcmp une double %%n%u, 0.0\n", k, k);
  } else if (type == ZX01_I64) {
    fprintf(out, "  %%a%u = bitcast double %%n%u to i64\n", k, k);
  } else {
    fprintf(out, "  %%a%u = fadd double %%n%u, -0.0\n", k, k);
  }
}

/* Run the typed body with arguments %aK and store its result as a value. */
static void typed_result(FILE *out, const ZxFunction *f, uint32_t id, const char *to) {
  const unsigned char *types = f->types;
  uint32_t result = types[f->arity];
  if (result) {
    fprintf(out, "  %%v = call %s @zx_t%u(i32 %%calls, ptr %%mem, ptr null",
            typed_ir(result), id);
  } else {
    fprintf(out, "  call void @zx_t%u(i32 %%calls, ptr %%mem, ptr null", id);
  }
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, ", %s %%a%u", typed_ir(types[k]), k);
  }
  fputs(")\n", out);
  int tag = ZX_VOID;
  const char *payload = "0.0";
  switch (result) {
  case ZX01_I32:
    fputs("  %n = uitofp i32 %v to double\n", out);
    tag = ZX_NUMBER;
    payload = "%n";
    break;
  case ZX01_I64:
    fputs("  %n = bitcast i64 %v to double\n", out);
    tag = ZX_WORD;
    payload = "%n";
    break;
  case ZX01_F32:
    fputs("  %n = fpext float %v to double\n", out);
    tag = ZX_NUMBER;
    payload = "%n";
    break;
  case ZX01_F64:
    tag = ZX_NUMBER;
    payload = "%v";
    break;
  case ZX01_BOOL:
    fputs("  %n = uitofp i1 %v to double\n", out);
    tag = ZX_BOOLEAN;
    payload = "%n";
    break;
  }
  fprintf(out,
          "  %%boxed = insertvalue %%Value {i32 %d, double 0.0}, double %s, 1\n"
          "  store %%Value %%boxed, ptr %s\n",
          tag, payload, to);
}

/* The managed entry used by the executor and dynamic callers. Arguments keep
 * the executor's checks; the result returns in the first register. */
static void typed_entry(FILE *out, const ZxFunction *f, uint32_t id, int unit) {
  fprintf(out,
          "define %si32 @fn_zx_%u(ptr %%ctx, ptr %%regs, ptr %%args, ptr %%locals, "
          "i32 %%argc) {\nentry:\n"
          "  %%calls = call i32 @zx_ir_typed_calls(ptr %%ctx)\n"
          "  %%mem = call ptr @zx_ir_typed_memory(ptr %%ctx)\n",
          unit ? "hidden " : "internal ", id);
  for (uint32_t k = 0; k < f->arity; k++) {
    if (f->types[k] == ZX01_I32) {
      fprintf(out, "  %%a%u = call i32 @zx_ir_typed_i32(ptr %%args, i32 %u)\n", k, k);
    } else if (f->types[k] == ZX01_I64) {
      fprintf(out, "  %%a%u = call i64 @zx_ir_typed_i64(ptr %%args, i32 %u)\n", k, k);
    } else {
      fprintf(out,
              "  %%p%u = getelementptr %%Value, ptr %%args, i32 %u, i32 1\n"
              "  %%n%u = load double, ptr %%p%u\n",
              k, k, k, k);
      typed_unboxed(out, f->types[k], k);
    }
  }
  typed_result(out, f, id, "%regs");
  fputs("  ret i32 0\n}\n", out);
}

/* The entry for managed native callers: the destination and argument registers
 * are constants of the call. An argument of another type takes the ordinary
 * call, which reports it. */
static void typed_caller(FILE *out, const ZxFunction *f, uint32_t id,
                         const NativeCalls *calls) {
  fprintf(out, "define %svoid @typed_zx_%u(ptr %%ctx, ptr %%regs, i32 %%to",
          calls->unit_bindings ? "hidden " : "internal ", id);
  for (uint32_t k = 0; k < f->arity; k++) {
    fprintf(out, ", i32 %%r%u", k);
  }
  fputs(") {\nentry:\n", out);
  if (f->arity) {
    fprintf(out, "  %%passed = alloca [%u x %%Value], align 16\n", f->arity);
  }
  fputs("  %d = getelementptr %Value, ptr %regs, i32 %to\n", out);
  char runtime_text[64];
  const char *runtime = runtime_operand(
      out, calls, calls->runtime_ids ? calls->runtime_ids[id] : id, 0, runtime_text);
  for (uint32_t k = 0; k < f->arity; k++) {
    uint32_t type = f->types[k];
    unsigned tag = type == ZX01_I64    ? ZX_WORD
                   : type == ZX01_BOOL ? ZX_BOOLEAN
                                       : ZX_NUMBER;
    fprintf(out,
            "  %%s%u = getelementptr %%Value, ptr %%regs, i32 %%r%u\n"
            "  %%tag%u = load i32, ptr %%s%u\n"
            "  %%is%u = icmp eq i32 %%tag%u, %u\n"
            "  %%p%u = getelementptr %%Value, ptr %%s%u, i32 0, i32 1\n"
            "  %%n%u = load double, ptr %%p%u\n",
            k, k, k, k, k, k, tag, k, k, k, k);
    if (type == ZX01_I32) {
      fprintf(out,
              "  %%a%u = call i32 @llvm.fptoui.sat.i32.f64(double %%n%u)\n"
              "  %%back%u = uitofp i32 %%a%u to double\n"
              "  %%whole%u = fcmp oeq double %%back%u, %%n%u\n"
              "  %%fit%u = and i1 %%is%u, %%whole%u\n",
              k, k, k, k, k, k, k, k, k, k);
    } else {
      typed_unboxed(out, type, k);
      fprintf(out, "  %%fit%u = and i1 %%is%u, true\n", k, k);
    }
    if (k) {
      fprintf(out, "  %%all%u = and i1 %%%s%u, %%fit%u\n", k, k == 1 ? "fit" : "all",
              k - 1, k);
    }
  }
  if (f->arity) {
    fprintf(out, "  br i1 %%%s%u, label %%fast, label %%slow, !prof !8\nslow:\n",
            f->arity == 1 ? "fit" : "all", f->arity - 1);
    for (uint32_t k = 0; k < f->arity; k++) {
      fprintf(out,
              "  %%to%u = getelementptr %%Value, ptr %%passed, i32 %u\n"
              "  call void @zx_value_copy(ptr %%to%u, ptr %%s%u)\n",
              k, k, k, k);
    }
    fprintf(out,
            "  call void @zx_ir_call_checked(ptr %%ctx, ptr %%d, i32 %s, ptr %%passed, "
            "i32 %u)\n  ret void\nfast:\n",
            runtime, f->arity);
  }
  fprintf(out,
          "  %%mem = call ptr @zx_ir_typed_enter(ptr %%ctx, i32 %s)\n"
          "  %%calls = call i32 @zx_ir_typed_calls(ptr %%ctx)\n",
          runtime);
  typed_result(out, f, id, "%d");
  fputs("  ret void\n}\n", out);
}

/* Tables that change with almost every edit of an app. The linker may inline a
 * runtime function that reads one into every module, together with the table,
 * and then has to optimize all these modules again. It never inlines the
 * contents of a weak symbol. */
#define TABLE_LINKAGE "weak hidden"

/* Which bodies read their arguments and write their result without a frame. */
static void typed_table(FILE *out, const ZxProgram *p, const unsigned char *typed,
                        const char *linkage) {
  fprintf(out, "@zx_frameless = %s constant [%u x i8] [", linkage, p->function_count);
  for (uint32_t i = 0; i < p->function_count; i++) {
    fprintf(out, "%si8 %u", i ? "," : "", typed[i] ? 1u : 0u);
  }
  fputs("]\n", out);
  /* Registers and locals of each function. */
  fprintf(out, "@zx_frame_sizes = %s constant [%u x i32] [", linkage,
          p->function_count * 2);
  for (uint32_t i = 0; i < p->function_count; i++) {
    const ZxFunction *f = p->functions + i;
    fprintf(out, "%si32 %u,i32 %u", i ? "," : "", f->registers, f->locals);
  }
  fputs("]\n", out);
}

/* Large managed bodies use bounded CFG regions. Outgoing edges return a ZX pc
 * to a nonrecursive dispatcher; guest returns carry bit 32. Values and call
 * scratch stay in the original invocation. No extra guest polls or calls. */
enum { NATIVE_REGION_OPS = TYPED_REGION_OPS };

static void region_end(FILE *out, const ZxFunction *f, uint32_t start, uint32_t end,
                       int terminated) {
  if (!terminated) {
    fprintf(out, "  br label %%L%u\n", end);
  }
  uint32_t targets[NATIVE_REGION_OPS + 1], count = 0;
  targets[count++] = end;
  for (uint32_t i = start; i < end; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      targets[count++] = op->args[op->op == ZX_OP_BRANCH];
    }
  }
  for (uint32_t k = 0; k < count; k++) {
    uint32_t pc = targets[k];
    if (pc >= start && pc < end) {
      continue;
    }
    int duplicate = 0;
    for (uint32_t j = 0; j < k; j++) {
      duplicate |= targets[j] == pc;
    }
    if (duplicate) {
      continue;
    }
    fprintf(out, "L%u:\n", pc);
    if (pc == f->length) {
      fputs("  call void @zx_ir_missing_return()\n  unreachable\n", out);
    } else {
      fprintf(out, "  ret i64 %u\n", pc);
    }
  }
  fputs("}\n", out);
}

static void region_begin(FILE *out, uint32_t id, uint32_t start, uint32_t end,
                         const unsigned char *label) {
  fprintf(out,
          "define internal i64 @zx_region_%u_%u(ptr %%ctx, ptr %%regs, "
          "ptr %%args, ptr %%locals, i32 %%argc, i32 %%pc, ptr %%borrow) "
          "noinline {\nentry:\n"
          "  switch i32 %%pc, label %%invalid [\n",
          id, start);
  for (uint32_t i = start; i < end; i++) {
    if (label[i]) {
      fprintf(out, "    i32 %u, label %%L%u\n", i, i);
    }
  }
  fputs("  ]\ninvalid:\n  unreachable\n", out);
}

#include "fast_loops.h"
#include "callbacks.h"

static int body_planned(FILE *out, const ZxFunction *f, uint32_t id, int heat,
                        int exported, const NativeCalls *calls,
                        const NativeRegions *plan, size_t *offsets, int sizing,
                        const ForwardedCode *code) {
  const uint32_t *reader = code->reader;
  unsigned char *label = calloc((size_t)f->length + 1, 1);
  unsigned char *boxed = calloc(f->locals ? f->locals : 1, 1);
  RegFact *facts = calloc(f->registers ? f->registers : 1, sizeof *facts);
  if (!label || !boxed || !facts) {
    zx_error("out of memory");
  }
  int has_set = 0;
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op >= sizeof names / sizeof *names || !names[op->op]) {
      zx_error("unknown native instruction");
    }
    has_set |= op->op == ZX_OP_SET;
    if (op->op == ZX_OP_CELL_LOCAL) {
      if (op->args[1] >= f->locals) {
        zx_error("bad native local");
      }
      boxed[op->args[1]] = 1;
    }
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t target = op->args[op->op == ZX_OP_BRANCH];
      if (target >= f->length) {
        zx_error("bad native jump");
      }
      label[target] = 1;
    }
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH || op->op == ZX_OP_RETURN) {
      label[i + 1] = 1;
    }
  }
  int regions = plan && plan->end;
  unsigned char *loop = calloc((size_t)f->length + 1, 1);
  if (!loop) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = f->code + i;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t to = op->args[op->op == ZX_OP_BRANCH];
      loop[to] |= to <= i;
    }
  }
  if (regions) {
    for (uint32_t i = 0; i < f->length; i = plan->end[i]) {
      label[i] = 1;
    }
  } else if (sizing) {
    /* Size unfused operations at explicit reload boundaries. This pass has no
     * output side effects; the shipping pass retains normal optimizations. */
    memset(label, 1, f->length);
  }
  fprintf(out,
          "define %si32 @fn_zx_%u(ptr %%ctx, ptr %%regs, ptr %%args, ptr "
          "%%locals, i32 %%argc) %s "
          "{\nentry:\n",
          calls && calls->unit_bindings ? "hidden "
          : exported                    ? ""
                                        : "internal ",
          id,
          f->length >= 8192 ? "noinline"
          : heat > 0        ? "hot"
          : heat < 0        ? "cold"
                            : "");
  if (has_set) {
    /* One local shared by disjoint pairs. LLVM promotes it to SSA across
       arithmetic guards, with null on every exit that ran the runtime. */
    fputs("  %borrow = alloca ptr\n", out);
  }
  Emitter e = {.out = out,
               .calls = calls,
               .f = f,
               .id = id,
               .facts = facts,
               .homes = code->homes,
               .slots = code->slots};
  if (e.homes) {
    fprintf(out, "  %%homes = alloca [%u x %%Value], align 16\n", e.homes);
  }
  TextAppends appends = {0};
  if (!regions && !sizing && !f->debug_scope) {
    appends = text_appends(calls, f, loop);
    e.appends = &appends;
    append_begin(&e, &appends);
  }
  FILE *functions = NULL; /* Fast loops, which follow the body. */
  CopyFlow blocks = {0};
  unsigned char *covered = NULL; /* What the fast loops written so far hold. */
  if (e.homes && !regions && !sizing && !f->debug_scope) {
    functions = host_tmpfile();
    e.resume = calloc((size_t)f->length + 1, 1);
    covered = calloc((size_t)f->length + 1, 1);
    if (!functions || !e.resume || !covered) {
      zx_error("out of memory");
    }
    e.has_borrow = has_set;
    if (!copy_flow(f, &blocks)) {
      memset(covered, 1, f->length);
    }
  }
  if (reader) {
    e.reader = reader;
    e.pending = calloc(f->registers + (size_t)1, sizeof *e.pending);
    if (!e.pending) {
      zx_error("out of memory");
    }
  }
  if (regions) {
    fputs("  br label %dispatch\ndispatch:\n"
          "  %pc = phi i32 [0, %entry], [%next, %dispatch]\n",
          out);
    region_target(out, f, id, plan, "");
    fprintf(out,
            "  %%result = call i64 %%helper(ptr %%ctx, ptr %%regs, ptr %%args, "
            "ptr %%locals, i32 %%argc, i32 %%pc, ptr %s)\n",
            has_set ? "%borrow" : "null");
    fputs("  %next = trunc i64 %result to i32\n"
          "  %done = icmp uge i64 %result, 4294967296\n"
          "  br i1 %done, label %returned, label %dispatch\n"
          "returned:\n  ret i32 %next\n}\n",
          out);
  }
  const ZxFunction *home = calls && calls->program ? calls->program->functions + id : f;
  RegisterFlow flow = register_flow(f, label, calls, home);
  if (f->code_lines && !regions) {
    e.line_edges = line_edges(f);
  }
  int terminated = 0;
  uint32_t released = 0;
  uint32_t typed_end = 0, region_start = 0, reads = 0;
  uint32_t *called = NULL; /* By call: the builtin left to it, plus one. */
  for (uint32_t i = 0; i < f->length; i++) {
    if (offsets) {
      offsets[i] = (size_t)ftell(out);
    }
    e.at = i;
    const ZxInstruction *op = f->code + i;
    const uint32_t *a = op->args;
    if (regions && (i == 0 || i == plan->end[region_start])) {
      if (i) {
        end_line(&e);
        region_end(out, f, region_start, i, terminated);
      }
      region_start = i;
      region_begin(out, id, i, plan->end[i], label);
      released = i;
      e.line = NULL;
      e.stored = 0;
      e.byte_store = 0;
      terminated = 1;
    }
    if (terminated || label[i] || (e.resume && e.resume[i])) {
      e.memory_pc = 0;
    }
    /* Keep typed loops in generated code. Replaying their arithmetic through
       the host's scalar trace dispatch can cost much more than the loop itself.
       A one-past index covers nested loops without rescanning each backedge. */
    switch (op->op) {
    case ZX_OP_I32:
    case ZX_OP_TYPED:
    case ZX_OP_TYPED_COMPARE:
    case ZX_OP_TYPED_CONVERT:
    case ZX_OP_TYPED_LOAD:
    case ZX_OP_TYPED_STORE:
      typed_end = i + 1;
      break;
    }
    if (label[i]) {
      if (!terminated) {
        if (op->op != ZX_OP_LINE) {
          end_line(&e);
        }
        fprintf(out, "  br label %%L%u\n", i);
      }
      fprintf(out, "L%u:\n", i);
      e.line = NULL;
      enter_line(&e, i, !terminated);
      append_label(&e, &appends, i);
      if (flow.entry && flow.entry[i]) {
        for (uint32_t j = 0; j < f->registers; ++j) {
          facts[j] = flow_fact(flow.entry[i][j]);
        }
      } else {
        invalidate_all(&e);
      }
      /* Numbers in registers leave a copy of the loop nothing to save. */
      if (loop[i] && !e.homes) {
        run_loop(&e, boxed, i);
      }
      if (loop[i] && functions && !covered[i]) {
        fast_loop(&e, code, &blocks, i, functions, covered);
      }
    } else if (e.resume && e.resume[i]) {
      fprintf(out, "  br label %%X%u\nX%u:\n", i, i);
      e.stored = 0;
      for (uint32_t j = 0; j < f->registers; j++) {
        facts[j].has_i32 = 0;
      }
    }
    terminated = 0;
    list_line(&e, i);
    if (op->op == ZX_OP_STRING) {
      uint32_t offset = length_property(&e, op, i, label);
      if (offset) {
        i += offset;
        continue;
      }
    }
    /* Fuse only a straight-line [...rest] whose temporary pack and spread
       flag cannot be observed later. A jump into the sequence, a live pack
       or an aliased input keeps the ordinary instructions. */
    if (op->op == ZX_OP_VARARGS && f->length - i >= 3 && !label[i + 1] &&
        !label[i + 2] && op[1].op == ZX_OP_BOOLEAN && op[1].args[1] &&
        op[2].op == ZX_OP_SPREAD_ARRAY && op[2].count == 3 && op[2].args[1] == a[0] &&
        op[2].args[2] == op[1].args[0] && a[0] != op[1].args[0]) {
      uint32_t dst = op[2].args[0], flag = op[1].args[0];
      if ((dst == a[0] || register_dead_after(f, i + 3, a[0])) &&
          (dst == flag || register_dead_after(f, i + 3, flag))) {
        flush_line(&e);
        runtime_runs(&e);
        fprintf(out, "  call void @zx_ir_rest_array(ptr %%ctx, i32 %u, i32 %u)\n", dst,
                a[1]);
        clear_fact(&e, a[0]);
        clear_fact(&e, flag);
        clear_fact(&e, dst);
        i += 2;
        continue;
      }
    }
    if (op->op == ZX_OP_BUILTIN &&
        (a[1] == ZX_BUILTIN_FROUND || a[1] == ZX_BUILTIN_VALUE_TYPE ||
         a[1] == ZX_BUILTIN_IS_BYTES || a[1] == ZX_BUILTIN_IS_CLOSURE ||
         a[1] == ZX_BUILTIN_LENGTH_OF || a[1] == ZX_BUILTIN_UNIT_AT ||
         a[1] == ZX_BUILTIN_SAME_VALUE || a[1] == ZX_BUILTIN_RESULT_TYPE) &&
        f->length - i >= 2 && !label[i + 1]) {
      /* Only cross a straight-line argument copy independent of the builtin.
         A branch into the move or call could supply a different callee. */
      uint32_t offset = 1;
      int tag_query = a[1] == ZX_BUILTIN_VALUE_TYPE || a[1] == ZX_BUILTIN_IS_BYTES ||
                      a[1] == ZX_BUILTIN_IS_CLOSURE;
      int unit = a[1] == ZX_BUILTIN_UNIT_AT;
      int storage = unit || a[1] == ZX_BUILTIN_LENGTH_OF;
      int same = a[1] == ZX_BUILTIN_SAME_VALUE;
      if ((tag_query || storage || same) && op[1].op == ZX_OP_MOVE &&
          op[1].args[0] != a[0] && op[1].args[1] != a[0] && f->length - i >= 3 &&
          !label[i + 2]) {
        offset = 2;
      }
      const ZxInstruction *call = op + offset;
      if (call->op == ZX_OP_CALL && call->count == (same || unit ? 4u : 3u) &&
          call->args[1] == a[0] && call->args[2] != a[0] &&
          (!(same || unit) || call->args[3] != a[0]) &&
          (offset == 1 || reads_copy(op + 1, call->args[2]) ||
           (same && reads_copy(op + 1, call->args[3])))) {
        int dead =
            call->args[0] == a[0] || register_dead_after(f, i + offset + 1, a[0]);
        if (same) {
          same_value_call(&e, op, call, i, dead);
        } else if (storage) {
          emit_storage_read(&e, op, call, i, dead);
        } else if (tag_query) {
          tag_query_call(&e, op, call, i, dead);
        } else if (a[1] == ZX_BUILTIN_RESULT_TYPE) {
          result_type_query(&e, op, call, i, dead);
        } else {
          fround_call(&e, op, call, i, dead);
        }
        i += offset;
        continue;
      }
    }
    if (op->op == ZX_OP_BUILTIN && a[1] == ZX_BUILTIN_IMUL && i + 1 < f->length &&
        !label[i + 1] && op[1].op == ZX_OP_CALL && op[1].count == 4 &&
        op[1].args[1] == a[0] && op[1].args[2] != a[0] && op[1].args[3] != a[0] &&
        (op[1].args[0] == a[0] || register_dead_after(f, i + 2, a[0]))) {
      imul_call(&e, op, op + 1, i);
      i++;
      continue;
    }
    if (regions || sizing || f->debug_scope) {
      reads = 0;
    } else if (op->op == ZX_OP_CALL && called && called[i]) {
      builtin_call(&e, f->code + called[i] - 1, op, i);
      continue;
    } else if ((reads = builtin_reader(&e, label, i))) {
      if (!called && !(called = calloc(f->length, sizeof *called))) {
        zx_error("out of memory");
      }
      called[reads] = i + 1;
      clear_fact(&e, a[0]);
      continue;
    }
    if (method_call(&e, op, i, label)) {
      i += 2;
      continue;
    }
    if (defer_load(&e, op, i)) {
      continue;
    }
    if (e.pending && op->op == ZX_OP_CALL) {
      uint32_t member = 0;
      for (uint32_t j = 2; j < op->count && !member; j++) {
        member = member_target(calls, get_fact(&e, a[j]).text);
      }
      if (deferred_call(&e, op, member)) {
        continue;
      }
    }
    if (scalar_call(&e, op, i)) {
      continue;
    }
    switch (op->op) {
    case ZX_OP_STRING:
    case ZX_OP_CAPTURE_GET:
      if (!context_read(&e, op, i)) {
        flush_line(&e);
        operation(&e, op);
      }
      clear_fact(&e, a[0]);
      if (op->op == ZX_OP_STRING && a[0] < f->registers) {
        facts[a[0]].text = a[1] + 1;
      }
      if (op->op == ZX_OP_CAPTURE_GET) {
        facts[a[0]].member = capture_target(calls, home, a[1]);
      }
      break;
    case ZX_OP_GLOBAL_GET:
    case ZX_OP_CLOSURE:
      if (!context_read(&e, op, i)) {
        flush_line(&e);
        operation(&e, op);
      }
      clear_fact(&e, a[0]);
      if (calls) {
        facts[a[0]].target = op->op == ZX_OP_GLOBAL_GET
                                 ? binding_target(calls, a[1], a[2])
                             : op->count == 2 ? call_target(calls, a[1])
                                              : 0;
      }
      break;
    case ZX_OP_RETURN:
      end_line(&e);
      if (regions) {
        fprintf(out, "  ret i64 %" PRIu64 "\n", UINT64_C(4294967296) + a[0]);
      } else {
        fprintf(out, "  ret i32 %u\n", frame_copy(&e, a[0], 1));
      }
      terminated = 1;
      break;
    case ZX_OP_JUMP:
      if (f->code[a[0]].op != ZX_OP_LINE) {
        end_line(&e);
      }
      e.line = NULL;
      if (a[0] < i && a[0] >= typed_end && !e.homes) {
        fprintf(out, "  call void @zx_ir_backedge(ptr %%ctx, i32 %u, i32 %u)\n", a[0],
                i);
      } else if (needs_poll(&e, a[0], i)) {
        fputs("  call void @zx_ir_poll(ptr %ctx)\n", out);
      }
      leave_line(&e, a[0]);
      fprintf(out, "  br label %%L%u\n", a[0]);
      terminated = 1;
      break;
    case ZX_OP_BRANCH:
      if (needs_poll(&e, a[1], i)) {
        fputs("  call void @zx_ir_poll(ptr %ctx)\n", out);
      }
      predicate(&e, i, a[0]);
      if (i + 1 >= f->length || f->code[i + 1].op != ZX_OP_LINE ||
          f->code[a[1]].op != ZX_OP_LINE) {
        end_line(&e);
      }
      e.line = NULL;
      leave_line(&e, i + 1);
      leave_line(&e, a[1]);
      fprintf(out, "  br i1 %%cond%u, label %%L%u, label %%L%u\n", i, i + 1, a[1]);
      terminated = 1;
      break;
    case ZX_OP_LINE:
      e.line = op;
      e.line_offset = UINT32_MAX;
      break;
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_NULL:
    case ZX_OP_UNDEFINED:
      if (op->op == ZX_OP_UNDEFINED && op->count == RELEASE_COUNT) {
        clear_fact(&e, a[0]);
        if (i >= released) {
          released = release_registers(&e, i, label);
        }
      } else {
        literal(&e, op, i);
      }
      release_frame(&e, code, a[0]);
      break;
    case ZX_OP_UNARY:
      if (!a[1]) {
        test_value(&e, op, i);
      } else if (a[1] >= 1 && a[1] <= 3) {
        unary_number(&e, op, i);
      } else {
        flush_line(&e);
        operation(&e, op);
        clear_fact(&e, a[0]);
      }
      break;
    case ZX_OP_CLEAR:
      clear_registers(&e, op, i, label);
      break;
    case ZX_OP_GET:
    case ZX_OP_SET: {
      uint32_t text = op->op == ZX_OP_GET ? get_fact(&e, a[2]).text : 0;
      uint32_t member = member_target(calls, text);
      int table = text ? table_name(calls, text - 1) : -1;
      if (table >= 0 && !e.storage_path) {
        table_read(&e, op, i, table);
      }
      indexed(&e, op, i, label);
      if (table >= 0 && !e.storage_path) {
        fprintf(out, "  br label %%tableend%u\ntableend%u:\n", i, i);
      }
      if (member || table >= 0) {
        facts[a[0]] = (RegFact){.member = member, .table = (uint32_t)(table + 1)};
      }
      break;
    }
    case ZX_OP_LOCAL_GET:
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW: {
      /* A captured local may be rebound by a callback. Use the live cell
         helper in that case. All other locals are fixed slots in this frame. */
      int read = op->op == ZX_OP_LOCAL_GET;
      uint32_t slot = a[read ? 1 : 0];
      if (slot >= f->locals) {
        zx_error("bad native local");
      }
      if (boxed[slot] && op->op != ZX_OP_LOCAL_NEW) {
        flush_line(&e);
        operation(&e, op);
        if (read) {
          clear_fact(&e, a[0]);
          facts[a[0]].member = local_target(calls, home, slot);
        }
        break;
      }
      address(&e, i, read ? "d" : "a", a[read ? 0 : 1]);
      fprintf(out, "  %%%s%u = getelementptr %%Value, ptr %%locals, i32 %u\n",
              read ? "a" : "d", i, slot);
      fprintf(out, "  call void @zx_value_copy(ptr %%d%u, ptr %%a%u)\n", i, i);
      if (read) {
        clear_fact(&e, a[0]);
      }
      break;
    }
    case ZX_OP_ARGUMENT:
    case ZX_OP_MOVE:
      if (op->op == ZX_OP_ARGUMENT) {
        if (a[1] >= f->arity) {
          address(&e, i, "d", a[0]);
          fprintf(out,
                  "  %%has%u = icmp ugt i32 %%argc, %u\n  br i1 %%has%u, label "
                  "%%present%u, label %%absent%u\npresent%u:\n",
                  i, a[1], i, i, i, i);
          fprintf(out,
                  "  %%a%u = getelementptr %%Value, ptr %%args, i32 %u\n"
                  "  call void @zx_value_copy(ptr %%d%u, ptr %%a%u)\n",
                  i, a[1], i, i);
          fprintf(out,
                  "  br label %%join%u\nabsent%u:\n  store %%Value zeroinitializer, "
                  "ptr %%d%u\n  br label %%join%u\njoin%u:\n",
                  i, i, i, i, i);
          clear_fact(&e, a[0]);
          break;
        }
        fprintf(out, "  %%a%u = getelementptr %%Value, ptr %%args, i32 %u\n", i, a[1]);
        address(&e, i, "d", a[0]);
        fprintf(out, "  call void @zx_value_copy(ptr %%d%u, ptr %%a%u)\n", i, i);
        unsigned char ptype = f->parameters[a[1]];
        if (ptype == ZX_NUMBER || ptype == ZX_BOOLEAN) {
          facts[a[0]] = (RegFact){.known = 1, .tag = ptype};
        } else {
          clear_fact(&e, a[0]);
        }
      } else {
        copy_register(&e, i, a[0], a[1]);
        facts[a[0]] = get_fact(&e, a[1]);
        if (a[0] != a[1]) {
          release_frame(&e, code, a[0]);
        }
      }
      break;
    case ZX_OP_ARITH:
      binary(&e, op, i);
      break;
    case ZX_OP_METHOD:
      text_method_call(&e, op, i);
      break;
    case ZX_OP_TYPED_UNBOX:
      unbox_value(&e, op, i);
      break;
    case ZX_OP_I32:
      i32_op(&e, op, i);
      break;
    case ZX_OP_TYPED:
      typed_arithmetic(&e, op, i);
      break;
    case ZX_OP_TYPED_LOAD:
      flush_line(&e);
      if (a[1] < ZX_LOAD_VALUE) {
        memory_load(&e, op, i);
      } else {
        operation(&e, op);
        clear_fact(&e, a[0]);
      }
      break;
    case ZX_OP_TYPED_STORE:
      flush_line(&e);
      if (a[0] < ZX_STORE_VALUE) {
        memory_store(&e, op, i);
      } else {
        operation(&e, op);
      }
      break;
    case ZX_OP_TYPED_CONVERT:
      typed_convert_op(&e, op, i);
      break;
    case ZX_OP_TYPED_SELECT:
      typed_select_op(&e, op, i);
      break;
    case ZX_OP_I32_ARGUMENT:
      i32_argument(&e, op, i);
      break;
    case ZX_OP_DIRECT: {
      if (direct_body_target(calls, a[1])) {
        uint32_t t = a[1];
        uint32_t rt = calls->runtime_ids ? calls->runtime_ids[t] : t;
        char runtime_text[64];
        const char *runtime =
            runtime_operand(e.out, calls, rt, i * 3 + 1, runtime_text);
        flush_line(&e);
        shared_call(&e, op, "zx_shared_call_direct");
        fprintf(e.out, ", i32 %s, ptr @fn_zx_%u)\n", runtime, t);
        clear_fact(&e, a[0]);
        break;
      }
      flush_line(&e);
      if (typed_call(&e, op)) {
        break;
      }
      operation(&e, op);
      if (op->count) {
        clear_fact(&e, a[0]);
      }
      break;
    }
    case ZX_OP_CALL: {
      uint32_t target = calls ? get_fact(&e, a[1]).target : 0;
      uint32_t member = 0;
      for (uint32_t j = 2; j < op->count && !member; j++) {
        member = member_target(calls, get_fact(&e, a[j]).text);
      }
      if (target && direct_body_target(calls, target - 1) &&
          !calls->scalar[target - 1]) {
        const ZxFunction *callee = calls->program->functions + target - 1;
        /* The ordinary call gives undefined to parameters without an argument. */
        if (callee->result != ZX_RESULT_ASYNC && callee->result != ZX_RESULT_PACK &&
            op->count - 2 >= callee->arity) {
          uint32_t t = target - 1;
          uint32_t rt = calls->runtime_ids ? calls->runtime_ids[t] : t;
          flush_line(&e);
          if (e.byte_store) {
            fputs("  store ptr null, ptr %borrow\n", e.out);
          }
          if (!guarded_call(&e, op, t, 0)) {
            char runtime_text[64];
            const char *runtime =
                runtime_operand(e.out, calls, rt, i * 3 + 2, runtime_text);
            shared_call(&e, op, "zx_shared_call_known");
            fprintf(e.out, ", i32 %s, ptr @fn_zx_%u)\n", runtime, t);
          }
          clear_fact(&e, a[0]);
          facts[a[0]].member = member;
          break;
        }
      }
      flush_line(&e);
      dynamic_call(&e, op);
      if (op->count) {
        clear_fact(&e, a[0]);
        facts[a[0]].member = member;
      }
      break;
    }
    default:
      flush_line(&e);
      operation(&e, op);
      if (op->count) {
        clear_fact(&e, a[0]);
      }
      break;
    }
  }
  free(loop);
  free(called);
  free(appends.group);
  free(appends.loops);
  free(e.line_edges);
  if (offsets) {
    offsets[f->length] = (size_t)ftell(out);
  }
  if (regions) {
    end_line(&e);
    region_end(out, f, region_start, f->length, terminated);
    region_table(out, f, id, plan, "");
  }
  if (!regions && terminated && f->length &&
      f->code[f->length - 1].op == ZX_OP_BRANCH) {
    fprintf(out, "L%u:\n", f->length);
    terminated = 0;
  }
  if (!regions && !terminated) {
    flush_line(&e);
    fputs("  call void @zx_ir_missing_return()\n  unreachable\n", out);
  }
  if (!regions) {
    fputs("}\n", out);
  }
  if (functions) {
    size_t size;
    char *text = native_read_stream(functions, &size);
    fputs(text, out);
    free(text);
    free(e.resume);
    free(covered);
    copy_flow_dispose(&blocks);
  }
  if (!sizing) {
    emit_operands(&e);
    field_caches(&e);
  }
  free(flow.entry);
  free(flow.storage);
  operands_dispose(&e.operands);
  operands_dispose(&e.indices);
  free(e.pending);
  free(e.field_sites);
  free(e.wire.args);
  free(facts);
  free(boxed);
  free(label);
  return e.uses_dense_slot;
}

/* Regions of a large function are functions of their own, which share only the
 * frame, so such a function keeps its numbers there. */
static int body(FILE *out, const ZxFunction *f, uint32_t id, int heat, int exported,
                const NativeCalls *calls) {
  const ZxFunction *source = f;
  const ZxFunction *home = calls && calls->program ? calls->program->functions + id : f;
  ForwardedCode forwarded;
  NativeRegions plan;
  for (int homes = 1;; homes = 0) {
    forwarded = (ForwardedCode){0};
    f = forward_registers(source, &forwarded, calls, home, homes);
    char *text = NULL;
    size_t size = 0;
    size_t *offsets = calloc((size_t)f->length + 1, sizeof *offsets);
    FILE *sizing = host_tmpfile();
    if (!offsets || !sizing) {
      zx_error("out of memory");
    }
    body_planned(sizing, f, id, heat, exported, calls, NULL, offsets, 1, &forwarded);
    text = native_read_stream(sizing, &size);
    plan = native_regions(f, text, offsets, 0, NATIVE_REGION_LINES);
    free(text);
    free(offsets);
    if (!plan.end || !forwarded.homes) {
      break;
    }
    free(plan.end);
    forwarded_dispose(&forwarded);
  }
  int result =
      body_planned(out, f, id, heat, exported, calls, &plan, NULL, 0, &forwarded);
  free(plan.end);
  forwarded_dispose(&forwarded);
  return result;
}

/* Only a value of the requested type may be dereferenced. The target's
 * pointer width selects the heap prefix for both 32- and 64-bit images. */
static void heap_query(FILE *out, const char *name, int type, int builtin) {
  _Static_assert(offsetof(ZxHeap, builtin) == sizeof(void *) + 2 &&
                     sizeof(((ZxHeap *)0)->builtin) == 2,
                 "update the LLVM heap prefix for this heap layout");
  fprintf(out,
          "define internal i32 @zx_%s_tag(ptr %%a) alwaysinline {\n"
          "  %%tag = load i32, ptr %%a\n"
          "  %%matches = icmp eq i32 %%tag, %d\n"
          "  br i1 %%matches, label %%check, label %%other\n"
          "other:\n  ret i32 0\n"
          "check:\n"
          "  %%slot = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%heap = load ptr, ptr %%slot\n"
          "  %%field = getelementptr {ptr, i16, i16}, ptr %%heap, i32 0, i32 2\n"
          "  %%kind = load i16, ptr %%field\n"
          "  %%found = icmp eq i16 %%kind, %d\n"
          "  %%result = zext i1 %%found to i32\n  ret i32 %%result\n}\n",
          name, type, builtin);
}

static void declarations(FILE *out, const NativeCalls *calls, int inline_rounding) {
  rounding_helpers(out, inline_rounding);
  context_reads(out, calls);
  remainder_helper(out);
  word_division_helper(out);
  wide_division_helpers(out);
  wide_number_helpers(out);
  heap_query(out, "byte_string", ZX_STRING, ZX_HEAP_BYTES);
  heap_query(out, "closure", ZX_FUNCTION, ZX_HEAP_CLOSURE);
  /* Compare immutable short keys without constructing a builtin call. The
     representation tag does not participate in storage equality. Use four
     code units per comparison, overlapping the last word for a partial tail.
     Very short strings use individual units. Long spans stay in the runtime. */
  _Static_assert(sizeof(size_t) == sizeof(void *) &&
                     offsetof(ZxHeap, length) == sizeof(void *) + 8 &&
                     offsetof(ZxHeap, text) == 3 * sizeof(void *) + 8 &&
                     sizeof(*((ZxHeap *)0)->text) == 2,
                 "update the LLVM text layout");
  fprintf(out,
          "%%Text = type {ptr, i16, i16, i32, ptr, ptr, ptr}\n"
          "define internal i32 @zx_same_units(ptr %%p, ptr %%q) noinline {\n"
          "entry:\n"
          "  %%lp = getelementptr %%Text, ptr %%p, i32 0, i32 4\n"
          "  %%lq = getelementptr %%Text, ptr %%q, i32 0, i32 4\n"
          "  %%a = load ptr, ptr %%lp\n"
          "  %%b = load ptr, ptr %%lq\n"
          "  %%match = icmp eq ptr %%a, %%b\n"
          "  br i1 %%match, label %%size, label %%different\n"
          "size:\n"
          "  %%n = ptrtoint ptr %%a to i64\n"
          "  %%short = icmp ule i64 %%n, %u\n"
          "  br i1 %%short, label %%check, label %%long\n"
          "long:\n  ret i32 -1\n",
          ZX_SHORT_TEXT_LIMIT);
  fputs("check:\n"
        "  %empty = icmp eq i64 %n, 0\n"
        "  br i1 %empty, label %same, label %start\n"
        "start:\n"
        "  %xp = getelementptr %Text, ptr %p, i32 0, i32 6\n"
        "  %yp = getelementptr %Text, ptr %q, i32 0, i32 6\n"
        "  %x = load ptr, ptr %xp\n"
        "  %y = load ptr, ptr %yp\n"
        "  %wide = icmp uge i64 %n, 4\n"
        "  br i1 %wide, label %words, label %compare\n"
        "words:\n"
        "  %last = sub i64 %n, 4\n"
        "  br label %word\n"
        "word:\n"
        "  %off = phi i64 [ 0, %words ], [ %more, %step ]\n"
        "  %xa = getelementptr i16, ptr %x, i64 %off\n"
        "  %ya = getelementptr i16, ptr %y, i64 %off\n"
        "  %xw = load i64, ptr %xa, align 2\n"
        "  %yw = load i64, ptr %ya, align 2\n"
        "  %weq = icmp eq i64 %xw, %yw\n"
        "  br i1 %weq, label %step, label %different\n"
        "step:\n"
        "  %tail = icmp eq i64 %off, %last\n"
        "  %inc = add i64 %off, 4\n"
        "  %inside = icmp ult i64 %inc, %last\n"
        "  %more = select i1 %inside, i64 %inc, i64 %last\n"
        "  br i1 %tail, label %same, label %word\n"
        "compare:\n"
        "  %i = phi i64 [ 0, %start ], [ %next, %advance ]\n"
        "  %xi = getelementptr i16, ptr %x, i64 %i\n"
        "  %yi = getelementptr i16, ptr %y, i64 %i\n"
        "  %u = load i16, ptr %xi\n"
        "  %v = load i16, ptr %yi\n"
        "  %eq = icmp eq i16 %u, %v\n"
        "  br i1 %eq, label %advance, label %different\n"
        "advance:\n"
        "  %next = add i64 %i, 1\n"
        "  %done = icmp eq i64 %next, %n\n"
        "  br i1 %done, label %same, label %compare\n"
        "different:\n  ret i32 0\n"
        "same:\n  ret i32 1\n}\n",
        out);
  /* Match storage_equal. Only reference tags read pointers. Ordered numeric
     equality preserves signed zero and makes NaN unequal to itself. */
  fprintf(out,
          "define internal i32 @zx_same_tagged(ptr %%a, ptr %%b) alwaysinline {\n"
          "  %%ta = load i32, ptr %%a\n"
          "  %%tb = load i32, ptr %%b\n"
          "  %%match = icmp eq i32 %%ta, %%tb\n"
          "  br i1 %%match, label %%kind, label %%different\n"
          "different:\n  ret i32 0\n"
          "kind:\n"
          "  %%x = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%y = getelementptr %%Value, ptr %%b, i32 0, i32 1\n"
          "  switch i32 %%ta, label %%reference [\n"
          "    i32 %u, label %%same\n    i32 %u, label %%same\n"
          "    i32 %u, label %%numeric\n    i32 %u, label %%numeric\n  ]\n"
          "same:\n  ret i32 1\n"
          "numeric:\n"
          "  %%u = load double, ptr %%x\n  %%v = load double, ptr %%y\n"
          "  %%eq = fcmp oeq double %%u, %%v\n"
          "  %%result = zext i1 %%eq to i32\n  ret i32 %%result\n"
          "reference:\n"
          "  %%p = load ptr, ptr %%x\n  %%q = load ptr, ptr %%y\n"
          "  %%identity = icmp eq ptr %%p, %%q\n"
          "  br i1 %%identity, label %%same, label %%distinct\n"
          "distinct:\n"
          "  %%text = icmp eq i32 %%ta, %u\n"
          "  br i1 %%text, label %%units, label %%different\n"
          "units:\n"
          "  %%answer = call i32 @zx_same_units(ptr %%p, ptr %%q)\n"
          "  ret i32 %%answer\n}\n",
          ZX_VOID, ZX_NULL, ZX_NUMBER, ZX_BOOLEAN, ZX_STRING);
  fputs(
      "declare void @llvm.memset.p0.i64(ptr nocapture writeonly, i8, i64, i1 immarg)\n"
      "declare double @llvm.arithmetic.fence.f64(double)\n"
      "declare double @llvm.trunc.f64(double)\n"
      "declare double @llvm.floor.f64(double)\n"
      "declare double @llvm.ceil.f64(double)\n"
      "declare double @llvm.sqrt.f64(double)\n"
      "declare float @llvm.trunc.f32(float)\n"
      "declare float @llvm.floor.f32(float)\n"
      "declare float @llvm.ceil.f32(float)\n"
      "declare float @llvm.sqrt.f32(float)\n"
      /* Copy a register as its tag and payload words. An aggregate copy spans
         both separately stored fields and so defeats store forwarding. */
      /* Empties each register from the first on that has its bit in the mask. */
      "define internal void @zx_release_registers(ptr %first, i64 %mask) noinline {\n"
      "entry:\n  br label %next\n"
      "next:\n"
      "  %reg = phi ptr [ %first, %entry ], [ %after, %done ]\n"
      "  %bits = phi i64 [ %mask, %entry ], [ %rest, %done ]\n"
      "  %bit = trunc i64 %bits to i1\n"
      "  br i1 %bit, label %empty, label %done\n"
      "empty:\n  store i32 0, ptr %reg\n  br label %done\n"
      "done:\n"
      "  %after = getelementptr %Value, ptr %reg, i32 1\n"
      "  %rest = lshr i64 %bits, 1\n"
      "  %more = icmp ne i64 %rest, 0\n"
      "  br i1 %more, label %next, label %end\n"
      "end:\n  ret void\n}\n"
      "define internal void @zx_value_copy(ptr %d, ptr %a) alwaysinline {\n"
      "  %t = load i32, ptr %a\n"
      "  store i32 %t, ptr %d\n"
      "  %ap = getelementptr %Value, ptr %a, i32 0, i32 1\n"
      "  %dp = getelementptr %Value, ptr %d, i32 0, i32 1\n"
      "  %p = load i64, ptr %ap\n"
      "  store i64 %p, ptr %dp\n"
      "  ret void\n"
      "}\n",
      out);
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs("void @zx_shared_arguments(ptr %regs, ptr %buffer, ptr %indices, "
        "i32 %count) noinline {\nentry:\n"
        "  %empty = icmp eq i32 %count, 0\n"
        "  br i1 %empty, label %done, label %copy\ncopy:\n"
        "  %i = phi i32 [0, %entry], [%next, %copy]\n"
        "  %index = getelementptr i32, ptr %indices, i32 %i\n"
        "  %reg = load i32, ptr %index\n"
        "  %source = getelementptr %Value, ptr %regs, i32 %reg\n"
        "  %destination = getelementptr %Value, ptr %buffer, i32 %i\n"
        "  call void @zx_value_copy(ptr %destination, ptr %source)\n"
        "  %next = add i32 %i, 1\n"
        "  %more = icmp ult i32 %next, %count\n"
        "  br i1 %more, label %copy, label %done\ndone:\n  ret void\n}\n"
        "@zx_ir_context_size = external hidden constant i32\n"
        /* One body per kind of call and unit. A call site passes its operand words
         * (destination, callee, arguments) instead of carrying the sequence. */
        "define internal void @zx_run_body(ptr %child, ptr %regs, ptr %words, "
        "ptr %arguments, i32 %n, ptr %body, ptr %rp, ptr %lp) alwaysinline {\n"
        "  %child_regs = load ptr, ptr %rp\n  %child_locals = load ptr, ptr %lp\n"
        "  %result = alloca %Value, align 16\n"
        "  %slot = call i32 %body(ptr %child, ptr %child_regs, ptr %arguments, "
        "ptr %child_locals, i32 %n)\n"
        "  %returned = getelementptr %Value, ptr %child_regs, i32 %slot\n"
        "  call void @zx_value_copy(ptr %result, ptr %returned)\n"
        "  call void @zx_ir_direct_leave(ptr %child, ptr %result)\n"
        "  %dst = load i32, ptr %words\n"
        "  %d = getelementptr %Value, ptr %regs, i32 %dst\n"
        "  call void @zx_value_copy(ptr %d, ptr %result)\n  ret void\n}\n",
        out);
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs(
      "void @zx_shared_call_direct(ptr %ctx, ptr %regs, ptr %words, "
      "i32 %count, i32 %runtime, ptr %body) noinline {\n"
      "  call void @zx_ir_poll(ptr %ctx)\n"
      "  %n = sub i32 %count, 2\n"
      "  %size = load i32, ptr @zx_ir_context_size\n"
      "  %child = alloca i8, i32 %size, align 16\n"
      "  %arguments = alloca %Value, i32 %n, align 16\n"
      "  %rp = alloca ptr\n  %lp = alloca ptr\n"
      "  %from = getelementptr i32, ptr %words, i32 2\n"
      "  call void @zx_shared_arguments(ptr %regs, ptr %arguments, ptr %from, i32 %n)\n"
      "  call void @zx_ir_direct_enter_id(ptr %ctx, ptr %child, i32 %runtime, "
      "ptr %arguments, i32 %n, ptr %rp, ptr %lp)\n"
      "  call void @zx_run_body(ptr %child, ptr %regs, ptr %words, ptr %arguments, "
      "i32 %n, ptr %body, ptr %rp, ptr %lp)\n  ret void\n}\n",
      out);
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs(
      "void @zx_shared_call_known(ptr %ctx, ptr %regs, ptr %words, "
      "i32 %count, i32 %runtime, ptr %body) noinline {\nentry:\n"
      "  call void @zx_ir_poll(ptr %ctx)\n"
      "  %callee_word = getelementptr i32, ptr %words, i32 1\n"
      "  %callee_index = load i32, ptr %callee_word\n"
      "  %callee = getelementptr %Value, ptr %regs, i32 %callee_index\n"
      "  %same = call i32 @zx_closure_is(ptr %callee, i32 %runtime)\n"
      "  %live = icmp ne i32 %same, 0\n"
      "  br i1 %live, label %fast, label %slow, !prof !8\n"
      "slow:\n  call void @zx_op_CALL(ptr %ctx, ptr %words, i32 %count)\n"
      "  ret void\nfast:\n"
      "  %n = sub i32 %count, 2\n"
      "  %size = load i32, ptr @zx_ir_context_size\n"
      "  %child = alloca i8, i32 %size, align 16\n"
      "  %arguments = alloca %Value, i32 %n, align 16\n"
      "  %rp = alloca ptr\n  %lp = alloca ptr\n"
      "  %from = getelementptr i32, ptr %words, i32 2\n"
      "  call void @zx_shared_arguments(ptr %regs, ptr %arguments, ptr %from, i32 %n)\n"
      "  call void @zx_ir_direct_enter_value(ptr %ctx, ptr %child, ptr %callee, "
      "ptr %arguments, i32 %n, i32 %runtime, ptr %rp, ptr %lp)\n"
      "  call void @zx_run_body(ptr %child, ptr %regs, ptr %words, ptr %arguments, "
      "i32 %n, ptr %body, ptr %rp, ptr %lp)\n  ret void\n}\n",
      out);
  /* Report a failed capture read. The runtime reads its operands as words. */
  fprintf(out,
          "define %s void @zx_shared_capture(ptr %%ctx, ptr %%ops) noinline {\n"
          "  %%words = alloca [2 x i32]\n"
          "  %%d = call i32 @zx_index(ptr %%ops, i32 0)\n"
          "  %%i = call i32 @zx_index(ptr %%ops, i32 1)\n"
          "  store i32 %%d, ptr %%words\n"
          "  %%ip = getelementptr i32, ptr %%words, i32 1\n"
          "  store i32 %%i, ptr %%ip\n"
          "  call void @zx_op_CAPTURE_GET(ptr %%ctx, ptr %%words, i32 2)\n"
          "  ret void\n}\n",
          shared_linkage(calls));
  /* The truth of register SLOT, at A. Units share one body. */
  fprintf(
      out,
      "define %s i1 @zx_shared_register_truth(ptr %%ctx, ptr %%a, i32 %%slot) %s {\n",
      shared_linkage(calls),
      calls && calls->unit_bindings ? "noinline" : "alwaysinline");
  fprintf(out,
          "entry:\n  %%tag = load i32, ptr %%a\n"
          "  switch i32 %%tag, label %%yes [\n"
          "    i32 %u, label %%number\n    i32 %u, label %%number\n"
          "    i32 %u, label %%no\n    i32 %u, label %%no\n"
          "    i32 %u, label %%ask\n    i32 %u, label %%ask\n  ]\n"
          "number:\n  %%p = getelementptr %%Value, ptr %%a, i32 0, i32 1\n"
          "  %%x = load double, ptr %%p\n  %%set = fcmp one double %%x, 0.0\n"
          "  ret i1 %%set\n"
          "ask:\n  %%t = call i32 @zx_ir_truth(ptr %%ctx, i32 %%slot)\n"
          "  %%full = icmp ne i32 %%t, 0\n  ret i1 %%full\n"
          "yes:\n  ret i1 true\nno:\n  ret i1 false\n}\n",
          ZX_NUMBER, ZX_BOOLEAN, ZX_VOID, ZX_NULL, ZX_STRING, ZX_USERDATA);
  /* The same for arguments that are already in place. */
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs("void @zx_shared_call_passed(ptr %ctx, ptr %d, ptr %callee, ptr %arguments, "
        "i32 %n, i32 %runtime, ptr %body) noinline {\nentry:\n"
        "  call void @zx_ir_poll(ptr %ctx)\n"
        "  %same = call i32 @zx_closure_is(ptr %callee, i32 %runtime)\n"
        "  %live = icmp ne i32 %same, 0\n"
        "  br i1 %live, label %fast, label %slow, !prof !8\n"
        "slow:\n  call void @zx_ir_call(ptr %ctx, ptr %d, ptr %callee, "
        "ptr %arguments, i32 %n)\n  ret void\nfast:\n"
        "  %size = load i32, ptr @zx_ir_context_size\n"
        "  %child = alloca i8, i32 %size, align 16\n"
        "  %result = alloca %Value, align 16\n"
        "  %rp = alloca ptr\n  %lp = alloca ptr\n"
        "  call void @zx_ir_direct_enter_value(ptr %ctx, ptr %child, ptr %callee, "
        "ptr %arguments, i32 %n, i32 %runtime, ptr %rp, ptr %lp)\n"
        "  %child_regs = load ptr, ptr %rp\n  %child_locals = load ptr, ptr %lp\n"
        "  %slot = call i32 %body(ptr %child, ptr %child_regs, ptr %arguments, "
        "ptr %child_locals, i32 %n)\n"
        "  %returned = getelementptr %Value, ptr %child_regs, i32 %slot\n"
        "  call void @zx_value_copy(ptr %result, ptr %returned)\n"
        "  call void @zx_ir_direct_leave(ptr %child, ptr %result)\n"
        "  call void @zx_value_copy(ptr %d, ptr %result)\n  ret void\n}\n",
        out);
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs(
      "void @zx_shared_call_value(ptr %ctx, ptr %regs, ptr %words, "
      "i32 %count) noinline {\n"
      "  %n = sub i32 %count, 2\n"
      "  %arguments = alloca %Value, i32 %n, align 16\n"
      "  %from = getelementptr i32, ptr %words, i32 2\n"
      "  call void @zx_shared_arguments(ptr %regs, ptr %arguments, ptr %from, i32 %n)\n"
      "  %dst = load i32, ptr %words\n"
      "  %d = getelementptr %Value, ptr %regs, i32 %dst\n"
      "  %callee_word = getelementptr i32, ptr %words, i32 1\n"
      "  %callee_index = load i32, ptr %callee_word\n"
      "  %callee = getelementptr %Value, ptr %regs, i32 %callee_index\n"
      "  call void @zx_ir_call(ptr %ctx, ptr %d, ptr %callee, ptr %arguments, i32 %n)\n"
      "  ret void\n}\n",
      out);
  /* The words of ARRAY, of BUILTIN and of the CALL that reads both. */
  fprintf(out, "define %s ", shared_linkage(calls));
  fputs("void @zx_shared_call_method(ptr %ctx, ptr %regs, ptr %words, "
        "i32 %count) noinline {\n"
        "  %n = sub i32 %count, 8\n"
        "  %arguments = alloca %Value, i32 %n, align 16\n"
        "  %from = getelementptr i32, ptr %words, i32 1\n"
        "  call void @zx_shared_arguments(ptr %regs, ptr %arguments, ptr %from, "
        "i32 %n)\n"
        "  %call = getelementptr i32, ptr %from, i32 %n\n"
        "  %dst_word = getelementptr i32, ptr %call, i32 2\n"
        "  %dst = load i32, ptr %dst_word\n"
        "  %d = getelementptr %Value, ptr %regs, i32 %dst\n"
        "  %callee_word = getelementptr i32, ptr %call, i32 4\n"
        "  %callee_index = load i32, ptr %callee_word\n"
        "  %callee = getelementptr %Value, ptr %regs, i32 %callee_index\n"
        "  %this_word = getelementptr i32, ptr %call, i32 5\n"
        "  %this_index = load i32, ptr %this_word\n"
        "  %this = getelementptr %Value, ptr %regs, i32 %this_index\n"
        "  call void @zx_ir_call_this(ptr %ctx, ptr %d, ptr %callee, ptr %this, "
        "ptr %arguments, i32 %n)\n"
        "  ret void\n}\n"
        "declare hidden void @zx_ir_call_this(ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden void @zx_ir_scalar_enter(ptr,ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden void @zx_ir_scalar_leave(ptr,ptr)\n"
        "declare hidden i32 @zx_ir_scalar_leaf(ptr,i32,i32)\n"
        "declare hidden i32 @zx_ir_units(ptr,ptr,ptr,ptr,ptr)\n"
        "declare hidden ptr @zx_ir_method(ptr,i32,i64,ptr)\n"
        "declare hidden ptr @zx_ir_made(ptr,i32,ptr,i32,i32)\n"
        "declare hidden ptr @zx_ir_room(ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_text_order(ptr,ptr) nounwind memory(read)\n"
        "declare hidden i32 @zx_ir_text_part(ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_table(ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_text_search(ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_text_concat(ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_table_method(ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_table_apply(ptr,ptr,ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden i32 @zx_ir_number_text(ptr,ptr,ptr)\n"
        "declare hidden i32 @zx_ir_digits(ptr,ptr) nounwind\n"
        "declare hidden i32 @zx_ir_text_append(ptr,ptr,ptr,ptr) nounwind\n"
        "declare hidden ptr @zx_ir_text_made(ptr,ptr,ptr) nounwind memory(read)\n"
        "declare hidden void @zx_ir_rest_array(ptr,i32,i32)\n"
        "declare hidden ptr @zx_ir_byte_get(ptr,ptr)\n"
        "declare hidden i32 @zx_ir_truth(ptr, i32)\ndeclare hidden void "
        "@zx_ir_poll(ptr)\ndeclare hidden void @zx_ir_backedge(ptr,i32,i32)\ndeclare "
        "hidden void @zx_ir_missing_return()\n"
        "declare hidden i32 @zx_ir_result_type(ptr,ptr)\n"
        "declare hidden void @zx_ir_call(ptr,ptr,ptr,ptr,i32)\n"
        "declare hidden void @zx_ir_direct_enter_id(ptr,ptr,i32,ptr,i32,ptr,ptr)\n"
        "declare hidden void @zx_ir_direct_enter_value(ptr,ptr,ptr,ptr,i32,i32,ptr,"
        "ptr)\n"
        "declare hidden void @zx_ir_direct_leave(ptr,ptr)\n"
        "declare hidden i32 @zx_ir_typed_calls(ptr)\n"
        "declare hidden i32 @zx_ir_typed_i32(ptr,i32)\n"
        "declare hidden i64 @zx_ir_typed_i64(ptr,i32)\n"
        "declare hidden void @zx_ir_typed_failure(ptr,ptr,i32,i32,i32) noreturn\n"
        "declare hidden i64 @zx_ir_typed_call(ptr,i32,i32,i32,...)\n"
        "declare hidden ptr @zx_ir_typed_memory(ptr)\n"
        "declare hidden ptr @zx_ir_typed_enter(ptr,i32)\n"
        "declare hidden void @zx_ir_call_checked(ptr,ptr,i32,ptr,i32)\n"
        "declare i32 @llvm.fptoui.sat.i32.f64(double)\n"
        "declare hidden void @zx_ir_memory_copy(ptr,i32,i32,i32)\n"
        "declare i1 @llvm.is.constant.i32(i32)\ndeclare void "
        "@llvm.memmove.p0.p0.i64(ptr,ptr,i64,i1)\n"
        "declare hidden i32 @zx_ir_memory(ptr,i32,i32,i32,i32)\n"
        /* zx_to_uint32 needs only the low word. Below 2^32 a direct unsigned
           conversion suffices. For exponents 32..83 the implicit bit is above
           the word: shift the fraction left by exponent-32, then extract bits
           20..51 (52-32 = 20). Larger finite values are multiples of 2^32.
           NaNs and infinities also yield zero. */
        "declare i64 @llvm.fptosi.sat.i64.f64(double)\n"
        "define internal i32 @zx_ir_word(double %x) alwaysinline nounwind {\n"
        "entry:\n"
        "  %bits = bitcast double %x to i64\n"
        "  %abs = and i64 %bits, 9223372036854775807\n"
        "  %exp = lshr i64 %abs, 52\n"
        "  %small = icmp ult i64 %exp, 1055\n"
        "  br i1 %small, label %near, label %wide, !prof !8\n"
        "near:\n"
        "  %magnitude = bitcast i64 %abs to double\n"
        "  %integer = fptoui double %magnitude to i32\n"
        "  br label %sign\n"
        "wide:\n"
        "  %outside = icmp uge i64 %exp, 1107\n"
        "  br i1 %outside, label %zero, label %align\n"
        "zero:\n"
        "  ret i32 0\n"
        "align:\n"
        "  %shift = sub i64 %exp, 1055\n"
        "  %scaled = shl i64 %abs, %shift\n"
        "  %whole = lshr i64 %scaled, 20\n"
        "  %low = trunc i64 %whole to i32\n"
        "  br label %sign\n"
        "sign:\n"
        "  %word = phi i32 [%integer, %near], [%low, %align]\n"
        "  %negative = icmp slt i64 %bits, 0\n"
        "  %negated = sub i32 0, %word\n"
        "  %result = select i1 %negative, i32 %negated, i32 %word\n"
        "  ret i32 %result\n"
        "}\n"
        "!0 = !{!\"zx linear memory\"}\n!1 = !{!\"zx memory base\", !0, i64 0}\n"
        "!2 = !{!1, !1, i64 0}\n!3 = !{!\"zx memory data\", !0, i64 0}\n"
        "!4 = !{!3, !3, i64 0}\n!5 = !{!\"zx module slot\", !0, i64 0}\n"
        "!6 = !{!5, !5, i64 0}\n!8 = !{!\"branch_weights\", i32 2000, i32 1}\n"
        "!9 = !{!\"zx header\", !0, i64 0}\n!10 = !{!9, !9, i64 0}\n"
        "!11 = !{!\"zx element\", !0, i64 0}\n!12 = !{!11, !11, i64 0}\n"
        "!13 = !{!\"zx item\", !0, i64 0}\n!14 = !{!13, !13, i64 0}\n"
        "!15 = !{!\"zx stack\", !0, i64 0}\n!16 = !{!15, !15, i64 0}\n!17 = !{}\n"
        "!18 = !{!\"branch_weights\", i32 1, i32 2000}\n",
        out);
#define ZX_COMPILED_OPS
#define ZX_INSTRUCTION(name, id, count, ...)                                           \
  fputs("declare hidden void @zx_op_" #name "(ptr,ptr,i32)\n", out);
#include "../../../zx/instructions.def"
#undef ZX_INSTRUCTION
#undef ZX_COMPILED_OPS
}

/* An in-process compiler needs one externally addressable entry, without
   the image, profile selection or application-wide dispatch table. */
void compiler_llvm_body(FILE *out, const ZxFunction *f, uint32_t id) {
  fputs("%Value = type {i32, double}\n", out);
  declarations(out, NULL, 0);
  if (body(out, f, id, 1, 1, NULL)) {
    dense_slot(out);
    string_unit(out);
    text_helpers(out);
    builtin_helpers(out);
  }
}

/* The owner supplies an immutable bounded group, with its root at ordinal zero.
 * No live program, heap, module slots or host pointers reach the worker. */
void compiler_llvm_guest(FILE *out, const ZxFunction *functions,
                         const uint32_t *runtime_ids, uint32_t count,
                         const CompilerNativeBinding *hints, uint32_t hint_count,
                         uint32_t context_size) {
  if (!count || !context_size) {
    zx_error("invalid guest native snapshot");
  }
  ZxProgram program = {.functions = (ZxFunction *)functions, .function_count = count};
  NativeCalls calls = {.program = &program,
                       .runtime_ids = runtime_ids,
                       .hints = hints,
                       .hint_count = hint_count};
  calls.scalar = calloc(count, 1);
  calls.number_result = calloc(count, 1);
  if (!calls.scalar || !calls.number_result) {
    zx_error("out of memory");
  }
  fputs("%Value = type {i32, double}\n", out);
  declarations(out, &calls, 0);
  for (uint32_t i = 0; i < count; i++) {
    calls.scalar[i] = scalar_function(functions + i);
    calls.number_result[i] = calls.scalar[i] && number_result(functions + i);
    if (calls.scalar[i]) {
      scalar_entry(out, functions + i, i, runtime_ids[i], context_size,
                   calls.number_result[i], &calls);
    }
  }
  int uses_dense_slot = 0;
  for (uint32_t i = 0; i < count; i++) {
    uses_dense_slot |= body(out, functions + i, i, 1, i == 0, &calls);
  }
  if (uses_dense_slot) {
    dense_slot(out);
    string_unit(out);
    text_helpers(out);
    builtin_helpers(out);
  }
  free(calls.scalar);
  free(calls.number_result);
}

static void native_feature_comments(FILE *out, const ZxProgram *p) {
  if (compiler_ui_features(p) & COMPILER_UI_3D) {
    fputs("; ZIRAN_UI_3D\n", out);
  }
  int scalar = 0;
  for (uint32_t i = 0; i < p->function_count && !scalar; i++) {
    const ZxFunction *f = &p->functions[i];
    for (uint32_t j = 0; j < f->length; j++) {
      const ZxInstruction *op = f->code + j;
      if (op->op == ZX_OP_BUILTIN && (op->args[1] == 12 || op->args[1] == 13)) {
        scalar = 1;
        break;
      }
    }
  }
  if (scalar) {
    fputs("; ZIRAN_SCALAR_DATA\n", out);
  }
}

void compiler_llvm(FILE *out, const ZxProgram *p, CompilerImage image,
                   int functions_only, const char *app_root, const signed char *heat,
                   const char *profile) {
  char digest[65];
  zx_sha256_hex((const char *)image.data, image.length, digest);
  unsigned char *selected = heat ? NULL : compiler_native_selection(p, digest);
  fprintf(out,
          "source_filename = \"ZX-%s\"\n%%Value = type {i32, double}\n@zx_image_digest "
          "= hidden constant [65 x i8] c\"%s\\00\"\n@zx_body_count = hidden constant "
          "i32 %u\n",
          digest, digest, p->function_count);
  if (profile && heat) {
    fprintf(out, "@zx_aot_profile_sha256 = constant [65 x i8] c\"%s\\00\"\n", profile);
  }
  if (!functions_only) {
    bytes(out, "zx_image", image.data, image.length);
    fprintf(out, "@zx_image_size = hidden constant i64 %zu\n", image.length);
    if (app_root) {
      bytes(out, "zx_app_root", (const unsigned char *)app_root, strlen(app_root) + 1);
    }
  }
  native_feature_comments(out, p);
  unsigned char *typed = typed_functions(p, selected);
  NativeCalls calls = native_calls(p, selected, typed);
  UnlikelyWays unlikely = unlikely_ways(p, typed);
  calls.unlikely = &unlikely;
  declarations(out, &calls, 0);
  StorageTargets storage = {0};
  calls.storage = &storage;
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (typed[i]) {
      typed_body(out, p, p->functions + i, i, &calls);
    }
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (calls.scalar[i]) {
      scalar_entry(out, p->functions + i, i, i, 0, calls.number_result[i], &calls);
    }
  }
  int uses_dense_slot = 0;
  for (int level = heat ? 1 : 0; level >= (heat ? -1 : 0); --level) {
    for (uint32_t i = 0; i < p->function_count; i++) {
      if (typed[i] && (!heat || heat[i] == level)) {
        typed_entry(out, p->functions + i, i, 0);
        typed_caller(out, p->functions + i, i, &calls);
      } else if ((!selected || selected[i]) && (!heat || heat[i] == level)) {
        uses_dense_slot |= body(out, p->functions + i, i, level, 0, &calls);
      }
    }
  }
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (callback_leaf(&calls, i)) {
      emit_callback(out, &calls, i);
    }
  }
  uses_dense_slot |= emit_storage_paths(out, &calls);
  if (uses_dense_slot) {
    dense_slot(out);
    string_unit(out);
    text_helpers(out);
    builtin_helpers(out);
  }
  callback_table(out, &calls, "hidden");
  fprintf(out, "@zx_bodies = hidden constant [%u x ptr] [", p->function_count);
  for (uint32_t i = 0; i < p->function_count; i++) {
    if (i) {
      fputc(',', out);
    }
    if (selected && !selected[i]) {
      fputs("ptr null", out);
    } else {
      fprintf(out, "ptr @fn_zx_%u", i);
    }
  }
  fputs("]\n", out);
  typed_table(out, p, typed, "hidden");
  for (uint32_t i = 0; i < p->module_count; i++) {
    free(calls.bindings[i]);
  }
  free(calls.bindings);
  storage_dispose(&storage);
  free(unlikely.fails);
  free(calls.scalar);
  free(calls.number_result);
  free(typed);
  free(selected);
}

static char *native_unit_path(const char *directory, const char *name) {
  size_t size = strlen(directory) + strlen(name) + 2;
  char *path = malloc(size);
  if (!path) {
    zx_error("out of memory");
  }
  snprintf(path, size, "%s/%s", directory, name);
  return path;
}

static FILE *native_unit_open(const char *directory, const char *name) {
  char *path = native_unit_path(directory, name);
  FILE *out = host_fopen(path, "w+b");
  if (!out) {
    zx_error("cannot open native unit %s", path);
  }
  free(path);
  return out;
}

static void native_unit_pic(FILE *out) {
  /* The bitcode also feeds a relocatable ThinLTO link on desktop. Preserve
   * position independence there before the existing PIE/provider link. */
  fputs("!llvm.module.flags = !{!7}\n!7 = !{i32 8, !\"PIC Level\", i32 2}\n", out);
}

static void native_unit_declarations(FILE *out, const NativeUnitNames *names,
                                     const NativeCalls *calls, uint32_t module,
                                     const unsigned char *functions,
                                     const unsigned char *modules) {
  const ZxProgram *p = names->program;
  for (uint32_t f = 0; f < p->function_count; f++) {
    unsigned char refs = functions[f];
    const ZxFunction *fn = p->functions + f;
    if (refs & NATIVE_UNIT_RUNTIME && module != UINT32_MAX) {
      fputc('@', out);
      native_unit_function_name(out, names, "zx_runtime_u_", f);
      fputs(" = external hidden constant i32\n", out);
    }
    if (fn->module == module) {
      continue;
    }
    if (refs & NATIVE_UNIT_BODY) {
      fputs("declare hidden i32 @", out);
      native_unit_function_name(out, names, "fn_zxu_", f);
      fputs("(ptr,ptr,ptr,ptr,i32)\n", out);
    }
    if (refs & NATIVE_UNIT_CALLBACK) {
      fputs("declare hidden i32 @", out);
      native_unit_function_name(out, names, "call_zxu_", f);
      fputs("(ptr,ptr,ptr,ptr)\n", out);
    }
    if (refs & NATIVE_UNIT_SCALAR) {
      fprintf(out, "declare hidden %s @",
              calls->number_result[f] ? "double" : "%Value");
      native_unit_function_name(out, names, "scalar_zxu_", f);
      fputs("(ptr,ptr", out);
      for (uint32_t a = 0; a < fn->arity; a++) {
        fputs(",double", out);
      }
      fputs(")\n", out);
    }
    if (refs & NATIVE_UNIT_TYPED) {
      if (!fn->types) {
        zx_error("invalid typed native unit reference");
      }
      fprintf(out, "declare hidden %s @", typed_ir(fn->types[fn->arity]));
      native_unit_function_name(out, names, "zx_tu_", f);
      fputs("(i32,ptr,ptr", out);
      for (uint32_t a = 0; a < fn->arity; a++) {
        fprintf(out, ",%s", typed_ir(fn->types[a]));
      }
      fputs(")\n", out);
    }
    if (refs & NATIVE_UNIT_CALLER) {
      fputs("declare hidden void @", out);
      native_unit_function_name(out, names, "typed_zxu_", f);
      fputs("(ptr,ptr,i32", out);
      for (uint32_t a = 0; a < fn->arity; a++) {
        fputs(",i32", out);
      }
      fputs(")\n", out);
    }
  }
  if (module != UINT32_MAX) {
    for (uint32_t m = 0; m < p->module_count; m++) {
      if (modules[m]) {
        fprintf(out, "@zx_module_u_%s = external hidden constant i32\n",
                names->modules[m]);
      }
    }
  }
}

static void native_unit_finish(const char *directory, const char *name,
                               const char *intermediate, FILE *input,
                               const NativeUnitNames *names, const NativeCalls *calls,
                               uint32_t module) {
  if (fflush(input) || ferror(input)) {
    zx_error("cannot finish native unit %s", name);
  }
  unsigned char *functions = calloc(names->program->function_count + (size_t)1, 1);
  unsigned char *modules = calloc(names->program->module_count + (size_t)1, 1);
  if (!functions || !modules) {
    zx_error("out of memory");
  }
  FILE *out = native_unit_open(directory, name);
  native_unit_rewrite(input, out, names, functions, modules);
  native_unit_declarations(out, names, calls, module, functions, modules);
  zx_finish_output(out);
  fclose(input);
  char *path = native_unit_path(directory, intermediate);
  if (remove(path)) {
    zx_error("cannot remove native unit intermediate %s", path);
  }
  free(path);
  free(functions);
  free(modules);
}

/* A module's initializer runs once. Unless it loops, interpreting it takes less
 * time than reading its compiled form from storage would, and no space. */
static unsigned char *without_startup(const ZxProgram *p) {
  unsigned char *selected = malloc(p->function_count + (size_t)1);
  if (!selected) {
    zx_error("out of memory");
  }
  memset(selected, 1, p->function_count + (size_t)1);
  for (uint32_t m = 0; m < p->module_count; m++) {
    const ZxFunction *f = p->functions + p->modules[m].init;
    int loops = 0;
    for (uint32_t i = 0; i < f->length; i++) {
      const ZxInstruction *op = f->code + i;
      loops |= (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) &&
               op->args[op->op == ZX_OP_BRANCH] <= i;
    }
    selected[p->modules[m].init] = (unsigned char)loops;
  }
  return selected;
}

/* Keep body bitcode independent of image-wide indices. Each module has a
 * separate binding unit, so ThinLTO imports of unchanged IDs and operands do
 * not depend on the app image digest or another module's changed constants.
 * SELECTED has a byte for each function to compile and is freed here; NULL asks
 * ZIRAN_NATIVE_PROFILE. */
void compiler_llvm_units(const char *directory, const ZxProgram *p, CompilerImage image,
                         int functions_only, const char *app_root,
                         unsigned char *selected, int inline_rounding) {
  char digest[65];
  zx_sha256_hex((const char *)image.data, image.length, digest);
  if (!selected) {
    selected = compiler_native_selection(p, digest);
  }
  if (!selected) {
    selected = without_startup(p);
  }
  unsigned char *typed = typed_functions(p, selected);
  NativeCalls calls = native_calls(p, selected, typed);
  UnlikelyWays unlikely = unlikely_ways(p, typed);
  calls.unlikely = &unlikely;
  StorageTargets storage = {0};
  calls.storage = &storage;
  NativeUnitNames names = native_unit_names(p);
  FILE *bindings = native_unit_open(directory, "bindings.emit");
  calls.unit_bindings = bindings;
  fprintf(bindings,
          "source_filename = \"ZX-bindings\"\n%%Value = type {i32, double}\n"
          "@zx_image_digest = " TABLE_LINKAGE " constant [65 x i8] c\"%s\\00\"\n"
          "@zx_body_count = " TABLE_LINKAGE " constant i32 %u\n",
          digest, p->function_count);
  native_unit_pic(bindings);
  if (!functions_only) {
    bytes(bindings, "zx_image", image.data, image.length);
    fprintf(bindings, "@zx_image_size = hidden constant i64 %zu\n", image.length);
    if (app_root) {
      bytes(bindings, "zx_app_root", (const unsigned char *)app_root,
            strlen(app_root) + 1);
    }
  }
  native_feature_comments(bindings, p);
  uint32_t *first = calloc(p->module_count + (size_t)1, sizeof *first);
  uint32_t *next = calloc(p->function_count + (size_t)1, sizeof *next);
  if (!first || !next) {
    zx_error("out of memory");
  }
  for (uint32_t f = p->function_count; f--;) {
    uint32_t m = p->functions[f].module;
    next[f] = first[m];
    first[m] = f + 1;
  }
  FILE *manifest = native_unit_open(directory, "units.list");
  fputs("app.ll\n", manifest);
  for (uint32_t m = 0; m < p->module_count; m++) {
    FILE *module_bindings = native_unit_open(directory, "module-bindings.emit");
    fprintf(
        module_bindings,
        "source_filename = \"ZX-module-bindings-%s\"\n%%Value = type {i32, double}\n",
        names.modules[m]);
    calls.unit_bindings = module_bindings;
    native_unit_pic(module_bindings);
    fprintf(module_bindings, "@zx_module_id_%u = hidden constant i32 %u\n", m, m);
    for (uint32_t f = first[m]; f; f = next[f - 1]) {
      fprintf(module_bindings, "@zx_runtime_id_%u = hidden constant i32 %u\n", f - 1,
              f - 1);
    }
    if (first[m]) {
      FILE *out = native_unit_open(directory, "unit.emit");
      fprintf(out, "source_filename = \"ZX-module-%s\"\n%%Value = type {i32, double}\n",
              names.modules[m]);
      declarations(out, &calls, inline_rounding);
      native_unit_pic(out);
      for (uint32_t f = first[m]; f; f = next[f - 1]) {
        if (typed[f - 1]) {
          typed_body(out, p, p->functions + f - 1, f - 1, &calls);
        }
      }
      for (uint32_t f = first[m]; f; f = next[f - 1]) {
        if (calls.scalar[f - 1]) {
          scalar_entry(out, p->functions + f - 1, f - 1, f - 1, 0,
                       calls.number_result[f - 1], &calls);
        }
      }
      int uses_dense_slot = 0;
      for (uint32_t f = first[m]; f; f = next[f - 1]) {
        if (typed[f - 1]) {
          typed_entry(out, p->functions + f - 1, f - 1, 1);
          typed_caller(out, p->functions + f - 1, f - 1, &calls);
        } else if (!selected || selected[f - 1]) {
          uses_dense_slot |= body(out, p->functions + f - 1, f - 1, 0, 0, &calls);
        }
      }
      for (uint32_t f = first[m]; f; f = next[f - 1]) {
        if (callback_leaf(&calls, f - 1)) {
          emit_callback(out, &calls, f - 1);
        }
      }
      uses_dense_slot |= emit_storage_paths(out, &calls);
      if (uses_dense_slot) {
        dense_slot(out);
        string_unit(out);
        text_helpers(out);
        builtin_helpers(out);
      }
      char name[80];
      snprintf(name, sizeof name, "module-%s.ll", names.modules[m]);
      native_unit_finish(directory, name, "unit.emit", out, &names, &calls, m);
      fprintf(manifest, "%s\n", name);
    }
    char binding_name[80];
    snprintf(binding_name, sizeof binding_name, "bindings-%s.ll", names.modules[m]);
    native_unit_finish(directory, binding_name, "module-bindings.emit", module_bindings,
                       &names, &calls, UINT32_MAX);
    fprintf(manifest, "%s\n", binding_name);
  }
  fprintf(bindings, "@zx_bodies = " TABLE_LINKAGE " constant [%u x ptr] [",
          p->function_count);
  for (uint32_t f = 0; f < p->function_count; f++) {
    if (f) {
      fputc(',', bindings);
    }
    if (selected && !selected[f]) {
      fputs("ptr null", bindings);
    } else {
      fprintf(bindings, "ptr @fn_zx_%u", f);
    }
  }
  fputs("]\n", bindings);
  typed_table(bindings, p, typed, TABLE_LINKAGE);
  callback_table(bindings, &calls, TABLE_LINKAGE);
  calls.unit_bindings = bindings;
  native_unit_finish(directory, "app.ll", "bindings.emit", bindings, &names, &calls,
                     UINT32_MAX);
  zx_finish_output(manifest);
  free(first);
  free(next);
  native_unit_names_dispose(&names);
  for (uint32_t m = 0; m < p->module_count; m++) {
    free(calls.bindings[m]);
  }
  free(calls.bindings);
  storage_dispose(&storage);
  free(unlikely.fails);
  free(calls.scalar);
  free(calls.number_result);
  free(typed);
  free(selected);
}
