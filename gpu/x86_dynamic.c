/* Prepares functions with dynamic values for the shaders. x86_dynamic.glsl says what
 * the machine code looks like. An operation without code of its own becomes a call of
 * the function that the interpreter uses for it. */
#include "x86_plan.h"
#ifdef ZIRAN_GPU
#include "../../zx/heap.h"
#include "../../zx/ops01.h"
#include "../../zx/typed.h"
#include "shaders/x86_layout.glsl"
#include "../codegen/native/register_dead.h"
#include <stdlib.h>
#include <string.h>

_Static_assert(CONTEXT_CLOSURE == offsetof(ZxNativeContext, frame) +
                                      offsetof(ZxFrame, closure) +
                                      offsetof(ZxValue, heap) &&
                   CONTEXT_LINE ==
                       offsetof(ZxNativeContext, frame) + offsetof(ZxFrame, line) &&
                   CONTEXT_STRINGS == offsetof(ZxNativeContext, strings) &&
                   CONTEXT_MODULES == offsetof(ZxNativeContext, modules) &&
                   MODULE_BYTES == sizeof(ZxModule) &&
                   MODULE_GLOBALS == offsetof(ZxModule, globals) &&
                   HEAP_ITEMS == offsetof(ZxHeap, items) && TAG_STRING == ZX_STRING &&
                   TAG_CELL == ZX_CELL && offsetof(ZxMemory, base) == 0,
               "the shaders expect another layout of the runtime's records");
_Static_assert(TAG_ARRAY == ZX_ARRAY && TAG_VOID == ZX_VOID &&
                   HEAP_BUILTIN == offsetof(ZxHeap, builtin) &&
                   HEAP_LENGTH == offsetof(ZxHeap, length) &&
                   HEAP_DATA == offsetof(ZxHeap, data) &&
                   HEAP_DATA == offsetof(ZxHeap, text) && TAG_FUNCTION == ZX_FUNCTION &&
                   ZX_HEAP_CLOSURE == -1 && ZX_HEAP_BYTES == 1 &&
                   HEAP_PROTOTYPE == offsetof(ZxHeap, array_prototype) &&
                   sizeof(((ZxHeap *)0)->builtin) == 2 && sizeof(ZxValue) == 16,
               "the shaders expect another array layout");
_Static_assert(ZX_LOAD_F32 == 6 && ZX_LOAD_F64 == 7 && ZX_LOAD_I64 == 5 &&
                   ZX_STORE_F32 == 4 && ZX_STORE_F64 == 5 && ZX_STORE_I64 == 3 &&
                   ZX_STORE_POINTER == 6,
               "the shaders know loads and stores by other numbers");

/* Facts within one block, plus numeric constants that survive all branches.
 * TAG is TAG_UNKNOWN when it is unknown. */
typedef struct {
  uint32_t tag;
  unsigned signed_word : 1; /* known to fit in a signed i32 */
  unsigned integral : 1;    /* numeric with no fractional part */
  uint32_t text;            /* a constant text, plus one */
  uint32_t pooled;          /* a constant number: where the data has it, or 0 */
  uint64_t bits;            /* and its bits */
} Fact;

enum {
  KNOWN_X = 1u << ITEM_OPERANDS_SHIFT,
  KNOWN_Y = 2u << ITEM_OPERANDS_SHIFT,
  /* A call with more arguments leaves them to the runtime. */
  MOST_ARGUMENTS = 16,
  MOST_CLEARED = 8
};

typedef struct {
  X86Plan *plan;
  const ZxFunction *f;
  uint32_t pc, block_start, count_end;
  Fact *facts, *entry;
  unsigned char *boxed; /* locals that closures share */
} Dynamic;

static Fact fact(const Dynamic *d, uint32_t r) {
  return r < d->f->registers ? d->facts[r] : (Fact){.tag = TAG_UNKNOWN};
}

/* Adds an item that writes TO, whose tag becomes TAG. */
static uint32_t *write(Dynamic *d, uint32_t kind, uint32_t detail, uint32_t tag,
                       uint32_t to, uint32_t x, uint32_t y, uint32_t z) {
  uint32_t *words = x86_add_item(d->plan, kind, 0, 0, to, x, y, z);
  words[ITEM_KIND] |= detail << ITEM_DETAIL_SHIFT;
  if (to != NO_REGISTER) {
    d->facts[to] = (Fact){.tag = tag};
  }
  return words;
}

/* Puts the operands of the operation where the runtime's function reads them, after
 * their number, and returns their offset. */
static uint32_t operands(Dynamic *d, int extra, uint32_t word) {
  const ZxInstruction *op = d->f->code + d->pc;
  X86Words *data = &d->plan->data;
  uint32_t *words = x86_add(data, op->count + (size_t)1 + (size_t)extra);
  words[0] = op->count;
  memcpy(words + 1, op->args, op->count * sizeof *words);
  if (extra) {
    words[op->count + 1] = word;
  }
  return (uint32_t)((size_t)(words + 1 - data->words) * 4);
}

/* Gives an item its way aside. */
static void aside(Dynamic *d, uint32_t *words) {
  words[ITEM_DATA] = operands(d, 0, 0);
  words[ITEM_LINE] |= (uint32_t)d->f->code[d->pc].op << HELPER_SHIFT;
}

/* An operation that is all WHICH's work. */
static void helper(Dynamic *d, uint32_t which, uint32_t to) {
  uint32_t offset = operands(d, 0, 0);
  uint32_t *words = write(d, KIND_HELPER, 0, TAG_UNKNOWN, to, 0, 0, 0);
  words[ITEM_DATA] = offset;
  words[ITEM_LINE] |= which << HELPER_SHIFT;
}

/* The register that an operation without code of its own writes, if any. */
static uint32_t written(const ZxInstruction *op) {
  switch (op->op) {
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
  case ZX_OP_GLOBAL_SET:
  case ZX_OP_CAPTURE_SET:
  case ZX_OP_SET:
  case ZX_OP_TYPED_STORE:
  case ZX_OP_LINE:
  case ZX_OP_CLEAR:
  case ZX_OP_THROW:
    return NO_REGISTER;
  default:
    return op->args[0];
  }
}

static void general(Dynamic *d) {
  const ZxInstruction *op = d->f->code + d->pc;
  helper(d, (uint32_t)op->op, written(op));
}

/* A number that an instruction can read from the data, or its register. */
static uint32_t number_operand(const Dynamic *d, uint32_t r) {
  uint32_t pooled = fact(d, r).pooled;
  return pooled ? POOLED | pooled : r;
}

/* The bit for operand I when register R is certain to have TAG. */
static uint32_t known(const Dynamic *d, uint32_t r, uint32_t tag, uint32_t bit) {
  return fact(d, r).tag == tag ? bit : 0;
}

static void constant(Dynamic *d, uint32_t to, uint32_t tag, uint64_t bits) {
  write(d, KIND_VALUE, tag, tag, to, (uint32_t)bits, (uint32_t)(bits >> 32), 0);
  if (tag == TAG_NUMBER) {
    d->facts[to].pooled = x86_wide_data(d->plan, bits);
    d->facts[to].bits = bits;
  }
}

/* A pooled operand or immediate needs no frame store if this instruction
 * consumes its last use in the same block. Replacing the last item keeps
 * any incoming edge to the constant at the same index.
 * Only use this for operations without a runtime path reading the frame. */
static void omit_constant(Dynamic *d, uint32_t to, uint32_t x, uint32_t y) {
  X86Words *items = &d->plan->items;
  const uint32_t *prev = items->words + items->count - ITEM_WORDS;
  uint32_t r = prev[ITEM_TO];
  if (x86_next(d->plan) > d->block_start && (prev[ITEM_KIND] & 255) == KIND_VALUE &&
      (r == x || r == y) && fact(d, r).pooled &&
      (r == to || register_dead_after(d->f, d->pc + 1, r))) {
    items->count -= ITEM_WORDS;
  }
}

/* Walk backward through dead copies within this block. Substitute all
 * occurrences together so repeated operands and copy chains stay ordered.
 * A call through a value still needs the register holding the callee. */
static void forward_inputs(Dynamic *d, uint32_t to, uint32_t keep, uint32_t *inputs,
                           uint32_t count) {
  X86Words *items = &d->plan->items;
  while (x86_next(d->plan) > d->block_start) {
    const uint32_t *prev = items->words + items->count - ITEM_WORDS;
    uint32_t r = prev[ITEM_TO], source = prev[ITEM_X];
    /* A proven unbox preserves both the tag and the payload. An unproven
     * one must still run its type check, even if the result is dead. */
    uint32_t kind = prev[ITEM_KIND] & 255;
    int identity =
        kind == KIND_COPY || (kind == KIND_UNBOX && (prev[ITEM_KIND] & KNOWN_X));
    if (!identity || (source & POOLED) || r == keep ||
        (r != to && !register_dead_after(d->f, d->pc + 1, r))) {
      break;
    }
    int used = 0;
    for (uint32_t k = 0; k < count; k++) {
      if (inputs[k] == r) {
        inputs[k] = source;
        used = 1;
      }
    }
    if (!used) {
      break;
    }
    items->count -= ITEM_WORDS;
  }
}

/* DETAIL is an operation of the wire format on doubles. */
static void math(Dynamic *d, uint32_t detail, uint32_t to, uint32_t x, uint32_t y,
                 int typed) {
  int one = detail == ZX01_NEG || detail == ZX01_SQRT;
  uint32_t bits = typed ? KNOWN_X | KNOWN_Y
                        : known(d, x, TAG_NUMBER, KNOWN_X) |
                              (one ? KNOWN_Y : known(d, y, TAG_NUMBER, KNOWN_Y));
  int certain = bits == (KNOWN_X | KNOWN_Y);
  uint32_t inputs[] = {number_operand(d, x), one ? 0 : number_operand(d, y)};
  if (certain) {
    /* A runtime retry would still read the original registers. */
    omit_constant(d, to, x, one ? NO_REGISTER : y);
    forward_inputs(d, to, NO_REGISTER, inputs, one ? 1 : 2);
  }
  uint32_t *words = write(d, KIND_MATH, detail, certain ? TAG_NUMBER : TAG_UNKNOWN, to,
                          inputs[0], inputs[1], 0);
  words[ITEM_KIND] |= bits;
  if (!certain) {
    aside(d, words);
  }
}

/* Whether register R has a constant i32, which goes to VALUE. */
static int word_constant(const Dynamic *d, uint32_t r, uint32_t *value) {
  Fact f = fact(d, r);
  double number;
  memcpy(&number, &f.bits, sizeof number);
  if (!f.pooled || !(number >= 0 && number <= UINT32_MAX) ||
      (uint32_t)number != number) {
    return 0;
  }
  *value = (uint32_t)number;
  return 1;
}

/* Both the signed numeric tag and its i32 conversion have the original bits.
 * A live query must not have overwritten the receiver. */
static int tag_comparison(Dynamic *d, uint32_t to, uint32_t *x, int converted) {
  X86Words *items = &d->plan->items;
  if (x86_next(d->plan) <= d->block_start) {
    return 0;
  }
  const uint32_t *tag = items->words + items->count - ITEM_WORDS;
  if ((tag[ITEM_KIND] & 255) != KIND_TAG || !!tag[ITEM_Z] != converted ||
      tag[ITEM_TO] != *x) {
    return 0;
  }
  if (*x == to || register_dead_after(d->f, d->pc + 1, *x)) {
    items->count -= ITEM_WORDS;
  } else if (tag[ITEM_X] == *x) {
    return 0;
  }
  *x = tag[ITEM_X];
  return 1;
}

/* A comparison of doubles by a predicate of the wire format. */
static void order(Dynamic *d, uint32_t predicate, uint32_t to, uint32_t x, uint32_t y,
                  int typed) {
  uint32_t bits =
      typed ? KNOWN_X | KNOWN_Y
            : known(d, x, TAG_NUMBER, KNOWN_X) | known(d, y, TAG_NUMBER, KNOWN_Y);
  int certain = bits == (KNOWN_X | KNOWN_Y);
  uint32_t inputs[] = {number_operand(d, x), number_operand(d, y)};
  if (certain) {
    omit_constant(d, to, x, y);
    forward_inputs(d, to, NO_REGISTER, inputs, 2);
    /* Equality with an exact nonnegative signed integer needs neither a
     * floating conversion nor an unordered branch. Either side can be the
     * constant. Keep fractional and out-of-range comparisons as doubles. */
    uint32_t immediate;
    if (predicate <= 1 &&
        (word_constant(d, y, &immediate) || word_constant(d, x, &immediate)) &&
        immediate <= INT32_MAX) {
      uint32_t receiver = inputs[(inputs[0] & POOLED) != 0];
      if (tag_comparison(d, to, &receiver, 0)) {
        uint32_t *item = write(d, KIND_WORD_ORDER, predicate, TAG_BOOLEAN, to, receiver,
                               immediate, 1);
        item[ITEM_KIND] |= KNOWN_Y | ZX01_I32 << ITEM_TYPE_SHIFT;
        return;
      }
    }
  }
  uint32_t *words = write(d, KIND_ORDER, predicate, certain ? TAG_BOOLEAN : TAG_UNKNOWN,
                          to, inputs[0], inputs[1], 0);
  words[ITEM_KIND] |= bits;
  if (!certain) {
    aside(d, words);
  }
}

/* An operation on integers. Y is NO_REGISTER if there is just one operand. */
static uint32_t *word(Dynamic *d, uint32_t kind, uint32_t detail, uint32_t type,
                      uint32_t tag, uint32_t to, uint32_t x, uint32_t y) {
  uint32_t bits = 0;
  if (type == ZX01_I32) {
    uint32_t left = x, right = y;
    bits |= word_constant(d, x, &x) ? KNOWN_X : 0;
    bits |= y != NO_REGISTER && word_constant(d, y, &y) ? KNOWN_Y : 0;
    if (bits && (kind == KIND_WORD_ORDER ||
                 (kind == KIND_WORD && (detail < ZX01_SDIV || detail > ZX01_UREM)))) {
      omit_constant(d, to, bits & KNOWN_X ? left : NO_REGISTER,
                    bits & KNOWN_Y ? right : NO_REGISTER);
    }
  }
  int compare_tag =
      kind == KIND_WORD_ORDER && bits == KNOWN_Y && tag_comparison(d, to, &x, 1);
  uint32_t *words = write(d, kind, detail, tag, to, x, y, compare_tag);
  words[ITEM_KIND] |= bits | type << ITEM_TYPE_SHIFT;
  return words;
}

static void integer(Dynamic *d, uint32_t detail, uint32_t type, uint32_t to, uint32_t x,
                    uint32_t y) {
  uint32_t *words =
      word(d, KIND_WORD, detail, type, type == ZX01_I64 ? TAG_UNKNOWN : TAG_NUMBER, to,
           x, detail == ZX01_NEG ? NO_REGISTER : y);
  if (type == ZX01_I32) {
    d->facts[to].integral = 1;
  }
  if (detail >= ZX01_SDIV && detail <= ZX01_UREM) {
    aside(d, words);
  }
}

/* The conversions that need no function of the runtime. */
static int converts_plainly(uint32_t mode, uint32_t from, uint32_t to) {
  switch (mode) {
  case 0:
    return from == ZX01_I64 && to == ZX01_I32;
  case 1:
  case 2:
    return from == ZX01_I32 && to == ZX01_I64;
  case 3:
    return to == ZX01_F64;
  case 4:
    return from == ZX01_I32;
  case 7:
  case 8:
    return 1;
  default:
    return 0;
  }
}

/* Produce the low 32 bits directly when a checked conversion consumes
 * the query's last use. Equality and heap tests already return 0 or 1.
 * Signed queries need zero extension before boxing the converted word. */
static int query_word(Dynamic *d, uint32_t to, uint32_t x) {
  if (x86_next(d->plan) <= d->block_start) {
    return 0;
  }
  X86Words *items = &d->plan->items;
  uint32_t *query = items->words + items->count - ITEM_WORDS;
  uint32_t kind = query[ITEM_KIND] & 255;
  if (query[ITEM_TO] != x ||
      (kind != KIND_TAG && kind != KIND_RESULT_TYPE && kind != KIND_SAME &&
       kind != KIND_HEAP_TEST) ||
      (x != to && !register_dead_after(d->f, d->pc + 1, x))) {
    return 0;
  }
  query[ITEM_TO] = to;
  query[ITEM_Z] = 1;
  d->facts[to] = (Fact){.tag = TAG_NUMBER, .integral = 1};
  return 1;
}

/* Range tests often compare a converted index with its original and then
 * convert it again on the fallthrough path. Keep the first checked conversion
 * (including its trap) and reuse its slot only across a pure comparison. */
static int checked_index(const Dynamic *d, uint32_t to, uint32_t x) {
  uint32_t end = x86_next(d->plan);
  if (x == to || end - d->block_start < 3) {
    return 0;
  }
  const uint32_t *branch = d->plan->items.words + (size_t)(end - 1) * ITEM_WORDS;
  const uint32_t *compare = branch - ITEM_WORDS;
  const uint32_t *cast = compare - ITEM_WORDS;
  /* As in branch_after and finish_order, a forward branch in this block
   * with flags alone leaves the comparison destination untouched. */
  return (branch[ITEM_KIND] & 255) == KIND_WHEN && branch[ITEM_Y] &&
         branch[ITEM_X] == compare[ITEM_TO] &&
         !(branch[ITEM_KIND] >> ITEM_DETAIL_SHIFT) &&
         (compare[ITEM_KIND] & (255 | KNOWN_X | KNOWN_Y)) ==
             (KIND_ORDER | KNOWN_X | KNOWN_Y) &&
         compare[ITEM_TO] != x &&
         cast[ITEM_KIND] == (KIND_CHANGE | ZX01_F64 << ITEM_TYPE_SHIFT |
                             ZX01_I32 << ITEM_RESULT_SHIFT | 6u << ITEM_DETAIL_SHIFT) &&
         cast[ITEM_X] == x && cast[ITEM_TO] == to;
}

static void convert(Dynamic *d, uint32_t mode, uint32_t from, uint32_t type,
                    uint32_t to, uint32_t x) {
  int checked = (mode == 5 || mode == 6) && type == ZX01_I32;
  if (!checked && !converts_plainly(mode, from, type)) {
    general(d);
    if (type == ZX01_I32 || type == ZX01_F32 || type == ZX01_F64) {
      d->facts[to].tag = TAG_NUMBER;
    }
    return;
  }
  if (checked && mode == 6 && from == ZX01_F64 && checked_index(d, to, x)) {
    d->facts[to] = (Fact){.tag = TAG_NUMBER, .integral = 1};
    return;
  }
  /* Dynamic i32 slots already hold the unsigned value as an exact double.
   * Treat widening as a copy so the next consumer can read its source. */
  if (mode == 4 && from == ZX01_I32 && type == ZX01_F64) {
    write(d, KIND_COPY, TAG_NUMBER, TAG_NUMBER, to, x, 0, 0);
    d->facts[to].integral = 1;
    return;
  }
  int fits = checked && mode == 5 && fact(d, x).signed_word;
  if (!checked || fits) {
    forward_inputs(d, to, NO_REGISTER, &x, 1);
  }
  if (fits && query_word(d, to, x)) {
    return;
  }
  uint32_t *words = write(d, KIND_CHANGE, mode,
                          type == ZX01_I64 ? TAG_UNKNOWN : TAG_NUMBER, to, x, 0, 0);
  words[ITEM_KIND] |= from << ITEM_TYPE_SHIFT | type << ITEM_RESULT_SHIFT;
  if (type == ZX01_I32 || (from == ZX01_I32 && type == ZX01_F64 && mode == 3)) {
    d->facts[to].integral = 1;
  }
  if (fits) {
    words[ITEM_KIND] |= KNOWN_X;
  } else if (checked) {
    aside(d, words);
  }
}

/* A call reads its arguments before writing the result. If the next move
 * consumes the temporary's last use, write directly to the destination.
 * A jump into the move must still see the original register. */
static int redirect_call(Dynamic *d, uint32_t to, uint32_t x) {
  if (x86_next(d->plan) <= d->block_start) {
    return 0;
  }
  X86Words *items = &d->plan->items;
  uint32_t *prev = items->words + items->count - ITEM_WORDS;
  uint32_t kind = prev[ITEM_KIND] & 255;
  if (prev[ITEM_TO] != x || (kind != KIND_CALL_ID && kind != KIND_CALL_VALUE) ||
      !register_dead_after(d->f, d->pc + 1, x)) {
    return 0;
  }
  prev[ITEM_TO] = to;
  d->facts[to] = d->facts[x];
  return 1;
}

/* Copies register X to a place that Y and Z name. */
static void copy(Dynamic *d, uint32_t kind, uint32_t to, uint32_t x, uint32_t y,
                 uint32_t z) {
  Fact f = fact(d, x);
  uint32_t *words = write(d, kind, f.tag, f.tag, to, number_operand(d, x), y, z);
  if (kind == KIND_CAPTURE_SET) {
    words[ITEM_X] = x;
    aside(d, words);
  }
  if (to != NO_REGISTER) {
    d->facts[to] = f;
  }
}

/* A small constant index fits a signed 32-bit displacement after scaling by sizeof
 * ZxValue. Other numeric keys are checked at runtime before addressing. */
static void indexed_read(Dynamic *d, uint32_t to, uint32_t base, uint32_t key) {
  uint32_t index = 0;
  int fixed = word_constant(d, key, &index) && index <= INT32_MAX / sizeof(ZxValue);
  uint32_t bits = known(d, key, TAG_NUMBER, KNOWN_Y);
  uint32_t mode = fixed ? 1 : fact(d, key).integral ? 2 : 0;
  uint32_t offset = operands(d, 0, 0);
  /* The runtime GET for holes, views and property access uses these too. */
  uint32_t *args = d->plan->data.words + offset / sizeof(uint32_t);
  bits |= known(d, base, TAG_ARRAY, KNOWN_X);
  forward_inputs(d, to, NO_REGISTER, args + 1, 2);
  base = args[1];
  key = args[2];
  uint32_t *words =
      write(d, KIND_INDEX, mode, TAG_UNKNOWN, to, base, key, fixed ? index : 0);
  words[ITEM_KIND] |= bits;
  words[ITEM_DATA] = offset;
  words[ITEM_LINE] |= HELPER_GET_ITEM << HELPER_SHIFT;
}

/* GET and SET with a constant name remember where the field was. */
static void property(Dynamic *d, uint32_t key, int read) {
  static const uint16_t length[] = {'l', 'e', 'n', 'g', 't', 'h'};
  static const uint16_t proto[] = {'_', '_', 'p', 'r', 'o', 't', 'o', '_', '_'};
  uint32_t to = read ? d->f->code[d->pc].args[0] : NO_REGISTER;
  uint32_t text = fact(d, key).text;
  if (!text) {
    if (read && (fact(d, key).tag == TAG_NUMBER || fact(d, key).tag == TAG_UNKNOWN)) {
      indexed_read(d, to, d->f->code[d->pc].args[1], key);
      return;
    }
    helper(d, read ? HELPER_GET_ITEM : HELPER_SET_ITEM, to);
    return;
  }
  const ZxHeap *name = d->plan->program->strings[text - 1].heap;
  if (name->length == 9 && !memcmp(name->text, proto, sizeof proto)) {
    general(d);
  } else if (read && name->length == 6 && !memcmp(name->text, length, sizeof length)) {
    uint32_t base = d->f->code[d->pc].args[1];
    uint32_t array = known(d, base, TAG_ARRAY, KNOWN_X);
    uint32_t *words = write(d, KIND_LENGTH, 0, TAG_UNKNOWN, to, base, 0, 0);
    words[ITEM_KIND] |= array;
    words[ITEM_DATA] = operands(d, 0, 0);
    words[ITEM_LINE] |= HELPER_GET_LENGTH << HELPER_SHIFT;
  } else {
    uint32_t offset = operands(d, 1, d->plan->place_count++);
    uint32_t *words = write(d, KIND_HELPER, 0, TAG_UNKNOWN, to, 0, 0, 0);
    words[ITEM_DATA] = offset;
    words[ITEM_LINE] |= (read ? HELPER_GET_FIELD : HELPER_SET_FIELD) << HELPER_SHIFT;
  }
}

static uint32_t argument_range(const uint32_t *args, uint32_t count) {
  for (uint32_t k = 1; k < count; k++) {
    if (args[k] != args[0] + k) {
      return NO_REGISTER;
    }
  }
  return count ? args[0] : NO_REGISTER;
}

/* A call of the value in A[1], or of function A[1]. */
static void call(Dynamic *d, const uint32_t *a, uint32_t count, int direct) {
  if (count > MOST_ARGUMENTS) {
    general(d);
    return;
  }
  /* The caller's frame stays rooted during the call. The helper reads
   * arguments before writing the result, even if it aliases one of them. */
  uint32_t first = argument_range(a + 2, count);
  uint32_t inputs[MOST_ARGUMENTS];
  if (count && (first == NO_REGISTER || count == 1)) {
    memcpy(inputs, a + 2, count * sizeof *inputs);
    forward_inputs(d, a[0], direct ? NO_REGISTER : a[1], inputs, count);
    first = argument_range(inputs, count);
    if (first == NO_REGISTER) {
      for (uint32_t k = 0; k < count; k++) {
        /* The original argument carries the fact at the point of use. A
         * forwarded register may have been overwritten by a later copy. */
        Fact f = fact(d, a[k + 2]);
        write(d, KIND_GIVE, f.tag, f.tag, NO_REGISTER,
              f.pooled ? POOLED | f.pooled : inputs[k], k, 0);
      }
    }
  }
  uint32_t *words = write(d, direct ? KIND_CALL_ID : KIND_CALL_VALUE, 0, TAG_UNKNOWN,
                          a[0], direct ? 0 : a[1], count, direct ? a[1] : 0);
  words[ITEM_DATA] = first;
  if (first != NO_REGISTER) {
    return;
  }
  uint32_t *function =
      d->plan->functions.words + d->plan->functions.count - FUNCTION_WORDS;
  if (function[FUNCTION_OUT] < count) {
    function[FUNCTION_OUT] = count;
  }
}

static void typed(Dynamic *d, const uint32_t *a) {
  if (a[1] == ZX01_I32 || a[1] == ZX01_I64) {
    integer(d, a[2], a[1], a[0], a[3], a[4]);
  } else if (a[1] == ZX01_F64 &&
             ((a[2] >= ZX01_ADD && a[2] <= ZX01_MUL) || a[2] == ZX01_DIV ||
              a[2] == ZX01_NEG || a[2] == ZX01_SQRT)) {
    math(d, a[2], a[0], a[3], a[4], 1);
  } else {
    general(d);
    d->facts[a[0]].tag = TAG_NUMBER;
  }
}

/* A register copy uses only moves, preserving integer comparison flags.
 * Link the two items only within one block and when the copies and both
 * successors leave the boolean unused. Floating comparisons can take a
 * runtime path, so keep those adjacent to their branch. */
static uint32_t across_copies(Dynamic *d, uint32_t test, uint32_t target) {
  uint32_t end = x86_next(d->plan);
  for (uint32_t i = end; i > d->block_start;) {
    uint32_t *item = d->plan->items.words + (size_t)--i * ITEM_WORDS;
    uint32_t kind = item[ITEM_KIND] & 255;
    if (kind == KIND_COPY && item[ITEM_TO] != test && item[ITEM_X] != test) {
      continue;
    }
    if (kind == KIND_WORD_ORDER && end - i > 1 && item[ITEM_TO] == test &&
        register_dead_after(d->f, d->pc + 1, test) &&
        register_dead_after(d->f, target, test)) {
      item[ITEM_DATA] = end - i;
      return end - i;
    }
    break;
  }
  return 0;
}

/* The true edge of a tag equality proves the receiver's type. Follow a
 * single chain of copies within this block. A jump target forgets the proof. */
static void tag_fallthrough(Dynamic *d, uint32_t test, uint32_t distance) {
  uint32_t end = x86_next(d->plan);
  if (end - d->block_start < distance) {
    return;
  }
  const uint32_t *item = d->plan->items.words + (size_t)(end - distance) * ITEM_WORDS;
  uint32_t kind = item[ITEM_KIND], r = item[ITEM_X];
  if ((kind & 255) != KIND_WORD_ORDER || (kind >> ITEM_DETAIL_SHIFT) != 0 ||
      !item[ITEM_Z] || item[ITEM_TO] != test || r == test) {
    return;
  }
  uint32_t tag = item[ITEM_Y];
  if (tag != TAG_NUMBER && tag != TAG_BOOLEAN && tag != TAG_STRING &&
      tag != TAG_ARRAY) {
    return;
  }
  for (uint32_t i = 1; i < distance; i++) {
    item += ITEM_WORDS;
    if (item[ITEM_X] == r) {
      r = item[ITEM_TO];
    } else if (item[ITEM_TO] == r) {
      return;
    }
  }
  d->facts[r].tag = tag;
}

/* A forward branch can consume the comparison flags alone if neither
 * successor reads the boolean or its unboxed copy. The shader also checks
 * labels before it uses flags across item boundaries. */
static int flags_only(const Dynamic *d, uint32_t test, uint32_t target) {
  if (target <= d->pc) {
    return 0;
  }
  const X86Words *items = &d->plan->items;
  const uint32_t *prev = items->words + items->count - ITEM_WORDS;
  if (prev[ITEM_TO] != test) {
    return 0;
  }
  if ((prev[ITEM_KIND] & 255) == KIND_SAME) {
    return register_dead_after(d->f, d->pc + 1, test) &&
           register_dead_after(d->f, target, test);
  }
  uint32_t source = test;
  if ((prev[ITEM_KIND] & 255) == KIND_UNBOX) {
    source = prev[ITEM_X];
    prev -= ITEM_WORDS;
  }
  uint32_t kind = prev[ITEM_KIND] & 255;
  if ((kind != KIND_ORDER && kind != KIND_WORD_ORDER) || prev[ITEM_TO] != source) {
    return 0;
  }
  return register_dead_after(d->f, d->pc + 1, test) &&
         register_dead_after(d->f, target, test) &&
         (source == test || (register_dead_after(d->f, d->pc + 1, source) &&
                             register_dead_after(d->f, target, source)));
}

static void operation(Dynamic *d) {
  static const unsigned char arithmetic[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV};
  static const unsigned char predicates[] = {0, 1, 10, 11, 12, 13};
  const ZxFunction *f = d->f;
  const ZxInstruction *op = f->code + d->pc;
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_LINE:
    break;
  case ZX_OP_UNDEFINED:
    constant(d, a[0], TAG_VOID, 0);
    break;
  case ZX_OP_NULL:
    constant(d, a[0], ZX_NULL, 0);
    break;
  case ZX_OP_NUMBER:
    constant(d, a[0], TAG_NUMBER, (uint64_t)a[1] | (uint64_t)a[2] << 32);
    break;
  case ZX_OP_BOOLEAN: {
    double number = a[1] != 0;
    uint64_t bits;
    memcpy(&bits, &number, sizeof bits);
    constant(d, a[0], TAG_BOOLEAN, bits);
    break;
  }
  case ZX_OP_TYPED_CONST: {
    ZxValue value = zx_typed_const(a[1], a[2], a[3]);
    if (a[1] == ZX01_I64) {
      general(d);
    } else {
      constant(d, a[0], (uint32_t)value.type, value.word);
    }
    break;
  }
  case ZX_OP_STRING:
    write(d, KIND_STRING, 0, TAG_STRING, a[0], a[1], 0, 0);
    d->facts[a[0]].text = a[1] + 1;
    break;
  case ZX_OP_MOVE:
    if (!redirect_call(d, a[0], a[1])) {
      copy(d, KIND_COPY, a[0], a[1], 0, 0);
    }
    break;
  case ZX_OP_ARGUMENT:
    if (a[1] < f->arity) {
      unsigned char tag = f->parameters[a[1]];
      write(d, KIND_GIVEN, 0, tag == ZX_NUMBER || tag == ZX_BOOLEAN ? tag : TAG_UNKNOWN,
            a[0], 0, a[1], 0);
    } else if (d->pc < d->count_end) {
      write(d, KIND_GIVEN, 1, TAG_UNKNOWN, a[0], 0, a[1], 0);
    } else {
      general(d);
    }
    break;
  case ZX_OP_LOCAL_GET:
    if (d->boxed[a[1]]) {
      general(d);
    } else {
      write(d, KIND_LOCAL_GET, 0, TAG_UNKNOWN, a[0], 0, a[1], 0);
    }
    break;
  case ZX_OP_LOCAL_SET:
  case ZX_OP_LOCAL_NEW:
    if (d->boxed[a[0]] && op->op == ZX_OP_LOCAL_SET) {
      general(d);
    } else {
      copy(d, KIND_LOCAL_SET, NO_REGISTER, a[1], a[0], 0);
    }
    break;
  case ZX_OP_GLOBAL_GET:
    write(d, KIND_SLOT_GET, 0, TAG_UNKNOWN, a[0], 0, a[1], a[2]);
    break;
  case ZX_OP_GLOBAL_SET:
    copy(d, KIND_SLOT_SET, NO_REGISTER, a[2], a[0], a[1]);
    break;
  case ZX_OP_CAPTURE_GET:
    aside(d, write(d, KIND_CAPTURE_GET, 0, TAG_UNKNOWN, a[0], 0, a[1], 0));
    break;
  case ZX_OP_CAPTURE_SET:
    copy(d, KIND_CAPTURE_SET, NO_REGISTER, a[1], a[0], 0);
    break;
  case ZX_OP_CLEAR:
    if (a[1] > MOST_CLEARED) {
      general(d);
    } else {
      write(d, KIND_EMPTY, 0, 0, NO_REGISTER, a[0], a[1], 0);
    }
    for (uint32_t k = 0; k < a[1] && a[0] + k < f->registers; k++) {
      d->facts[a[0] + k] = (Fact){.tag = TAG_VOID};
    }
    break;
  case ZX_OP_ARITH:
    if (a[1] < sizeof arithmetic) {
      math(d, arithmetic[a[1]], a[0], a[2], a[3], 0);
    } else if (a[1] >= 6 && a[1] <= 11) {
      order(d, predicates[a[1] - 6], a[0], a[2], a[3], 0);
    } else {
      general(d);
    }
    break;
  case ZX_OP_UNARY:
    if (a[1] == 0) {
      uint32_t tag = fact(d, a[2]).tag;
      uint32_t *words = write(d, KIND_OPPOSITE, tag, TAG_BOOLEAN, a[0], a[2], 0, 0);
      if (tag != TAG_NUMBER && tag != TAG_BOOLEAN) {
        aside(d, words);
      }
    } else if (a[1] == 1) {
      math(d, ZX01_NEG, a[0], a[2], a[2], 0);
    } else if (a[1] == 2) {
      /* Unary plus is an identity on numbers. A conversion supplied by the
         image can return any tag when the input is not a number. */
      uint32_t bit = known(d, a[2], TAG_NUMBER, KNOWN_X);
      uint32_t tag = bit || op->count == 3 ? TAG_NUMBER : TAG_UNKNOWN;
      uint32_t *words = write(d, KIND_UNBOX, TAG_NUMBER, tag, a[0], a[2], 0, 0);
      words[ITEM_KIND] |= bit;
      aside(d, words);
    } else {
      general(d);
    }
    break;
  case ZX_OP_TYPED_UNBOX:
    if (a[1] == ZX01_F64 || a[1] == ZX01_BOOL) {
      uint32_t tag = a[1] == ZX01_F64 ? TAG_NUMBER : TAG_BOOLEAN;
      uint32_t bit = known(d, a[2], tag, KNOWN_X);
      unsigned fits = fact(d, a[2]).signed_word;
      uint32_t *words = write(d, KIND_UNBOX, tag, tag, a[0], a[2], 0, 0);
      words[ITEM_KIND] |= bit;
      aside(d, words);
      d->facts[a[2]].tag = tag;
      d->facts[a[0]].signed_word = fits;
    } else {
      general(d);
    }
    break;
  case ZX_OP_TYPED:
    typed(d, a);
    break;
  case ZX_OP_TYPED_COMPARE:
    if (a[1] == ZX01_I32 || a[1] == ZX01_I64) {
      word(d, KIND_WORD_ORDER, a[2], a[1], TAG_BOOLEAN, a[0], a[3], a[4]);
    } else if (a[1] == ZX01_F32 || a[1] == ZX01_F64) {
      order(d, a[2], a[0], a[3], a[4], 1);
    } else {
      general(d);
      d->facts[a[0]].tag = TAG_BOOLEAN;
    }
    break;
  case ZX_OP_I32:
    if (a[1] == ZX01_CONVERT) {
      convert(d, a[2], ZX01_I32, ZX01_F64, a[0], a[3]);
    } else if (a[1] == ZX01_COMPARE) {
      word(d, KIND_WORD_ORDER, a[2], ZX01_I32, TAG_BOOLEAN, a[0], a[3], a[4]);
    } else {
      integer(d, a[1], ZX01_I32, a[0], a[3], a[4]);
    }
    break;
  case ZX_OP_TYPED_CONVERT:
    convert(d, a[1], a[2], a[3], a[0], a[4]);
    break;
  case ZX_OP_TYPED_SELECT: {
    uint32_t tag =
        fact(d, a[2]).tag == fact(d, a[3]).tag ? fact(d, a[2]).tag : TAG_UNKNOWN;
    uint32_t bit = known(d, a[1], TAG_BOOLEAN, KNOWN_X);
    uint32_t *words = write(d, KIND_CHOOSE, 0, tag, a[0], a[1], a[2], a[3]);
    words[ITEM_KIND] |= bit;
    aside(d, words);
    break;
  }
  case ZX_OP_TYPED_LOAD:
    if (a[1] < ZX_LOAD_VALUE) {
      word(d, KIND_READ, a[1], ZX01_I32, a[1] == ZX_LOAD_I64 ? TAG_UNKNOWN : TAG_NUMBER,
           a[0], a[2], NO_REGISTER);
    } else {
      general(d);
    }
    break;
  case ZX_OP_TYPED_STORE:
    if (a[0] < ZX_STORE_VALUE) {
      int whole = a[0] != ZX_STORE_F32 && a[0] != ZX_STORE_F64 && a[0] != ZX_STORE_I64;
      uint32_t address = a[1], value = whole ? a[2] : number_operand(d, a[2]);
      uint32_t bits = word_constant(d, a[1], &address) ? KNOWN_X : 0;
      bits |= whole && word_constant(d, a[2], &value) ? KNOWN_Y : 0;
      write(d, KIND_WRITE, a[0], 0, NO_REGISTER, address, value, 0)[ITEM_KIND] |= bits;
    } else {
      general(d);
    }
    break;
  case ZX_OP_GET:
    property(d, a[2], 1);
    break;
  case ZX_OP_SET:
    property(d, a[1], 0);
    break;
  case ZX_OP_CALL:
    call(d, a, op->count - 2, 0);
    break;
  case ZX_OP_DIRECT:
    call(d, a, op->count - 2, 1);
    break;
  case ZX_OP_JUMP:
    write(d, KIND_GO, a[0] <= d->pc, 0, NO_REGISTER, a[0], d->pc, a[0]);
    break;
  case ZX_OP_BRANCH: {
    uint32_t bit =
        known(d, a[0], TAG_BOOLEAN, KNOWN_X) | known(d, a[0], TAG_NUMBER, KNOWN_Y);
    int flags = flags_only(d, a[0], a[1]);
    uint32_t distance = !flags && a[1] > d->pc ? across_copies(d, a[0], a[1]) : 0;
    tag_fallthrough(d, a[0], distance ? distance : 1);
    uint32_t *branch =
        write(d, KIND_WHEN, a[1] <= d->pc, 0, NO_REGISTER, a[0], flags, a[1]);
    branch[ITEM_KIND] |= bit;
    branch[ITEM_DATA] = distance;
    break;
  }
  case ZX_OP_RETURN:
    write(d, KIND_ANSWER, fact(d, a[0]).tag, 0, NO_REGISTER, a[0], 0, 0);
    break;
  default:
    general(d);
    break;
  }
}

/* A jump into a builtin call could bring a different callee. Keep an
 * observable builtin register even when its call can be specialized. */
static int value_query(Dynamic *d, const uint32_t *places) {
  const ZxInstruction *op = d->f->code + d->pc;
  if (op->op != ZX_OP_BUILTIN || d->pc + 1 >= d->f->length || places[d->pc + 1]) {
    return 0;
  }
  int same = op->args[1] == ZX_BUILTIN_SAME_VALUE;
  int length = op->args[1] == ZX_BUILTIN_LENGTH_OF;
  int bytes = op->args[1] == ZX_BUILTIN_IS_BYTES;
  int closure = op->args[1] == ZX_BUILTIN_IS_CLOSURE;
  int unit = op->args[1] == ZX_BUILTIN_UNIT_AT;
  int result = op->args[1] == ZX_BUILTIN_RESULT_TYPE;
  int pair = same || unit;
  if (!pair && !length && !bytes && !closure && !result &&
      op->args[1] != ZX_BUILTIN_VALUE_TYPE) {
    return 0;
  }
  uint32_t callee = op->args[0];
  /* Neither end of an intervening argument copy may alias
   * the builtin, since a query miss can reload it after the copy. */
  uint32_t offset = 1;
  if (op[1].op == ZX_OP_MOVE && op[1].args[0] != callee && op[1].args[1] != callee &&
      d->f->length - d->pc >= 3 && !places[d->pc + 2]) {
    offset = 2;
  }
  const ZxInstruction *call = op + offset;
  const uint32_t *a = call->args;
  if (call->op != ZX_OP_CALL || call->count != (pair ? 4u : 3u) || a[1] != callee ||
      a[2] == callee || (pair && a[3] == callee)) {
    return 0;
  }
  int live = a[0] != callee && !register_dead_after(d->f, d->pc + offset + 1, callee);
  if (live) {
    general(d);
  }
  /* Read the original argument when the query consumes the last use of
   * the copy. Both operands may name it, even when the result replaces it. */
  uint32_t x = a[2], y = pair ? a[3] : 0;
  int forward = 0;
  if (offset == 2) {
    const uint32_t *move = op[1].args;
    forward =
        (x == move[0] || (pair && y == move[0])) &&
        (a[0] == move[0] || register_dead_after(d->f, d->pc + offset + 1, move[0]));
    if (forward) {
      if (x == move[0]) {
        x = move[1];
      }
      if (pair && y == move[0]) {
        y = move[1];
      }
    }
  }
  uint32_t load = (length || unit) && !live ? operands(d, 0, 0) : 0;
  for (uint32_t i = 1; i <= offset; i++) {
    uint32_t line = x86_line_of(d->f, ++d->pc);
    if (line) {
      d->plan->line = line & LINE_MASK;
    }
    if (i < offset && !forward) {
      operation(d);
    }
  }
  if (result) {
    write(d, KIND_RESULT_TYPE, 0, TAG_NUMBER, a[0], x, 0, 0);
    d->facts[a[0]].signed_word = 1;
    return 1;
  }
  if (bytes || closure) {
    write(d, KIND_HEAP_TEST, bytes ? TAG_STRING : TAG_FUNCTION, TAG_NUMBER, a[0], x,
          bytes ? ZX_HEAP_BYTES : (uint32_t)ZX_HEAP_CLOSURE, 0);
    d->facts[a[0]].signed_word = 1;
    return 1;
  }
  if (length || unit) {
    uint32_t bits =
        unit ? known(d, x, TAG_STRING, KNOWN_X) | known(d, y, TAG_NUMBER, KNOWN_Y)
             : known(d, x, TAG_ARRAY, KNOWN_X);
    uint32_t *words = write(d, unit ? KIND_UNIT : KIND_LENGTH, live ? 0 : ZX_OP_BUILTIN,
                            TAG_NUMBER, a[0], x, y, load);
    words[ITEM_KIND] |= bits;
    aside(d, words);
    /* The generic CALL on a miss must read the same arguments. */
    uint32_t *args = d->plan->data.words + words[ITEM_DATA] / sizeof(uint32_t);
    args[2] = x;
    if (unit) {
      args[3] = y;
    }
    return 1;
  }
  /* Storage equality never coerces tags. Put a known scalar first so the
   * shader need only check the other operand before comparing doubles. */
  uint32_t scalar = 0, bits = 0;
  if (same) {
    uint32_t left = fact(d, x).tag, right = fact(d, y).tag;
    if (left == TAG_NUMBER || left == TAG_BOOLEAN) {
      scalar = left;
      bits = known(d, y, scalar, KNOWN_Y);
    } else if (right == TAG_NUMBER || right == TAG_BOOLEAN) {
      scalar = right;
      uint32_t tmp = x;
      x = y;
      y = tmp;
    }
  }
  /* Only X can use a pooled operand. Y still supplies its tag on a miss. */
  if (scalar == TAG_NUMBER && x != y) {
    omit_constant(d, a[0], x, NO_REGISTER);
    x = number_operand(d, x);
  }
  write(d, same ? KIND_SAME : KIND_TAG, scalar, TAG_NUMBER, a[0], x, y, 0)[ITEM_KIND] |=
      bits;
  /* The signed tag and the equality bit are both exact i32 values. */
  d->facts[a[0]].signed_word = 1;
  return 1;
}

/* Before the first branch or jump target every instruction runs in order.
 * A numeric constant established there survives every join if no remaining
 * instruction can replace or clear its register. */
static void entry_constants(Dynamic *d, uint32_t start) {
  const ZxFunction *f = d->f;
  if (!start) {
    return;
  }
  for (uint32_t r = 0; r < f->registers; r++) {
    if (d->facts[r].pooled) {
      if (!d->entry) {
        d->entry = calloc(f->registers, sizeof *d->entry);
        if (!d->entry) {
          zx_error("out of memory");
        }
      }
      d->entry[r] = d->facts[r];
    }
  }
  if (!d->entry) {
    return;
  }
  for (uint32_t pc = start; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_CLEAR) {
      for (uint32_t k = 0; k < op->args[1] && op->args[0] + k < f->registers; k++) {
        d->entry[op->args[0] + k].pooled = 0;
      }
    } else if (op->op != ZX_OP_JUMP && op->op != ZX_OP_BRANCH &&
               op->op != ZX_OP_RETURN) {
      uint32_t r = written(op);
      if (r < f->registers) {
        d->entry[r].pooled = 0;
      }
    }
  }
}

static void forget(Dynamic *d) {
  for (uint32_t r = 0; r < d->f->registers; r++) {
    d->facts[r] =
        d->entry && d->entry[r].pooled ? d->entry[r] : (Fact){.tag = TAG_UNKNOWN};
  }
}

/* A frameless caller supplies a single result slot and no locals. Admit only
 * bounded operations that cannot poll, trap, call a helper or touch the heap.
 * In particular, checked operations need proof that their slow path is dead. */
static int private_item(const uint32_t *words) {
  uint32_t kind = words[ITEM_KIND], detail = kind >> ITEM_DETAIL_SHIFT;
  switch (kind & 255) {
  case KIND_VALUE:
  case KIND_COPY:
  case KIND_GIVEN:
  case KIND_TAG:
  case KIND_HEAP_TEST:
  case KIND_WORD_ORDER:
  case KIND_EMPTY:
  case KIND_ANSWER:
    return 1;
  case KIND_GO:
    return !detail;
  case KIND_WHEN:
    return !detail && (kind & (KNOWN_X | KNOWN_Y));
  case KIND_SAME:
  case KIND_OPPOSITE:
    /* Only scalar tags select the inline comparison or truth test. */
    return detail == TAG_NUMBER || detail == TAG_BOOLEAN;
  case KIND_UNBOX:
  case KIND_CHOOSE:
    return (kind & KNOWN_X) != 0;
  case KIND_MATH:
  case KIND_ORDER:
    return (kind & (KNOWN_X | KNOWN_Y)) == (KNOWN_X | KNOWN_Y);
  case KIND_WORD:
    return detail < OP_SDIV || detail > OP_UREM;
  case KIND_CHANGE:
    return (detail != 5 && detail != 6) || (kind & KNOWN_X);
  default:
    return 0;
  }
}

/* A private leaf has only forward edges and explicit register writes. A
 * converted tag computed before the first branch therefore dominates later
 * comparisons until either register is written, even on just one path. */
static void reuse_leaf_tag(X86Plan *plan, uint32_t first, uint32_t end) {
  uint32_t source = NO_REGISTER, tag = NO_REGISTER;
  uint32_t *query = NULL;
  int live = 0, reused = 0;
  for (uint32_t i = first; i < end; i++) {
    uint32_t *w = plan->items.words + (size_t)i * ITEM_WORDS;
    uint32_t kind = w[ITEM_KIND] & 255;
    if (tag == NO_REGISTER) {
      if (kind == KIND_GO || kind == KIND_WHEN) {
        return;
      }
      if (kind == KIND_TAG && w[ITEM_Z] && w[ITEM_X] != w[ITEM_TO]) {
        query = w;
        source = w[ITEM_X];
        tag = w[ITEM_TO];
      }
      continue;
    }
    if (kind == KIND_WORD_ORDER && !w[ITEM_Z] && w[ITEM_X] == tag &&
        (w[ITEM_KIND] & (KNOWN_X | KNOWN_Y)) == KNOWN_Y) {
      w[ITEM_X] = source;
      w[ITEM_Z] = 1;
      reused = 1;
    }
    /* Count even an immediate matching the register as a possible read. */
    live |= w[ITEM_X] == tag || w[ITEM_Y] == tag || w[ITEM_Z] == tag;
    if (kind == KIND_EMPTY || w[ITEM_TO] == source || w[ITEM_TO] == tag) {
      return;
    }
  }
  if (reused && !live) {
    /* All branches and their targets follow the query. Move the tail too.
     * Relative distances between comparisons and branches stay unchanged. */
    uint32_t *tail = plan->items.words + (size_t)end * ITEM_WORDS;
    for (uint32_t *w = query + ITEM_WORDS; w < tail; w += ITEM_WORDS) {
      uint32_t kind = w[ITEM_KIND] & 255;
      if (kind == KIND_GO || kind == KIND_WHEN) {
        w[ITEM_Z]--;
      }
    }
    memmove(query, query + ITEM_WORDS, (size_t)(tail - query) * sizeof *query);
    plan->items.count -= ITEM_WORDS;
  }
}

/* A null context can follow a bounded path to an answer using only the
   argument array and private registers. Every helper and call checks for
   that context before touching the frame. Never admit an unrecognized item,
   even in a block that appears unreachable. */
static int guarded_path(const X86Plan *plan, uint32_t first, uint32_t end) {
  enum { LIMIT = 320 };

  unsigned char answer[LIMIT + 1] = {0};
  if (end - first > LIMIT) {
    return 0;
  }
  int reads = 0;
  for (uint32_t i = end; i-- > first;) {
    const uint32_t *w = plan->items.words + (size_t)i * ITEM_WORDS;
    uint32_t kind = w[ITEM_KIND] & 255;
    int next = answer[i + 1 - first];
    switch (kind) {
    case KIND_ANSWER:
      next = 1;
      break;
    case KIND_GO:
    case KIND_WHEN:
      if (w[ITEM_Z] <= i || w[ITEM_Z] >= end || w[ITEM_KIND] >> ITEM_DETAIL_SHIFT) {
        return 0;
      }
      next = (kind == KIND_WHEN && next) || answer[w[ITEM_Z] - first];
      break;
    case KIND_HELPER:
    case KIND_CALL_ID:
    case KIND_CALL_VALUE:
      next = 0;
      break;
    case KIND_INDEX:
    case KIND_UNIT:
    case KIND_LENGTH:
      reads |= next;
      break;
    case KIND_GIVE:
    case KIND_SAME:
    case KIND_MATH:
    case KIND_ORDER:
    case KIND_UNBOX:
    case KIND_OPPOSITE:
    case KIND_CHOOSE:
    case KIND_CHANGE:
    case KIND_WORD:
      break;
    default:
      if (!private_item(w)) {
        return 0;
      }
    }
    answer[i - first] = (unsigned char)next;
  }
  return reads && answer[0];
}

/* R8D holds the argument count on entry. Stop at the first operation that
 * could reuse it or call a helper, including an argument whose displacement
 * cannot fit the signed offset of an x86 memory operand. */
static uint32_t count_prefix(const ZxFunction *f, uint32_t end) {
  for (uint32_t pc = 0; pc < end; pc++) {
    const ZxInstruction *op = f->code + pc;
    switch (op->op) {
    case ZX_OP_ARGUMENT:
      if (op->args[1] > INT32_MAX / sizeof(ZxValue)) {
        return pc;
      }
      break;
    case ZX_OP_LINE:
    case ZX_OP_MOVE:
    case ZX_OP_UNDEFINED:
    case ZX_OP_NULL:
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
      break;
    default:
      return pc;
    }
  }
  return end;
}

void x86_dynamic_function(X86Plan *plan, uint32_t id) {
  const ZxFunction *f = plan->program->functions + id;
  uint32_t *function = x86_add(&plan->functions, FUNCTION_WORDS);
  memset(function, 0, FUNCTION_WORDS * sizeof *function);
  function[FUNCTION_ID] = id;

  Dynamic d = {.plan = plan, .f = f};
  uint32_t *places = calloc(f->length + (size_t)1, sizeof *places);
  d.facts = calloc(f->registers + (size_t)1, sizeof *d.facts);
  d.boxed = calloc(f->locals + (size_t)1, 1);
  if (!places || !d.facts || !d.boxed) {
    zx_error("out of memory");
  }
  uint32_t split = f->length;
  int memory = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      uint32_t target = op->args[op->op == ZX_OP_BRANCH];
      places[target] = 1;
      if (pc < split) {
        split = pc;
      }
      if (target < split) {
        split = target;
      }
    } else if (op->op == ZX_OP_TYPED_LOAD || op->op == ZX_OP_TYPED_STORE) {
      memory = 1;
    } else if (op->op == ZX_OP_CELL_LOCAL) {
      d.boxed[op->args[1]] = 1;
    }
  }
  /* A typed memory base needs a runtime call in the prologue. SPLIT
   * excludes branches and their targets, including jumps back to entry. */
  d.count_end = memory ? 0 : count_prefix(f, split);
  forget(&d);
  function[FUNCTION_HEAD] = x86_next(plan);
  plan->line = 0;
  x86_add_item(plan, KIND_START, 0, 0, NO_REGISTER, 0, 0, 0);
  uint32_t first = x86_next(plan);
  d.block_start = first;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    if (pc == split) {
      entry_constants(&d, pc);
    }
    if (places[pc]) {
      d.block_start = x86_next(plan);
      forget(&d);
    }
    places[pc] = x86_next(plan);
    uint32_t line = x86_line_of(f, pc);
    plan->line = line ? line & LINE_MASK : plan->line;
    d.pc = pc;
    if (value_query(&d, places)) {
      pc = d.pc;
    } else {
      operation(&d);
    }
  }
  places[f->length] = x86_next(plan);
  x86_add_item(plan, KIND_TAIL, 0, 0, NO_REGISTER, 0, 0, 0);
  /* Only the emitted items need these bases. General operations use the context. */
  uint32_t saved = 0;
  int leaf = f->registers && f->registers <= 16 && f->length <= 96 && f->length &&
             f->code[f->length - 1].op == ZX_OP_RETURN;
  for (uint32_t i = first; i < places[f->length]; i++) {
    uint32_t *words = plan->items.words + i * (size_t)ITEM_WORDS;
    uint32_t kind = words[ITEM_KIND] & 255;
    leaf = leaf && private_item(words);
    if (kind == KIND_GO || kind == KIND_WHEN) {
      leaf = leaf && words[ITEM_Z] < f->length;
      words[ITEM_Z] = places[words[ITEM_Z]];
    } else if (kind == KIND_LOCAL_GET || kind == KIND_LOCAL_SET) {
      saved |= SAVE_LOCALS;
    } else if (kind == KIND_GIVEN) {
      saved |= SAVE_ARGUMENTS;
    } else if (kind == KIND_STRING) {
      saved |= SAVE_STRINGS;
    } else if (kind == KIND_READ || kind == KIND_WRITE) {
      saved |= SAVE_MEMORY;
    }
  }
  uint32_t *head = plan->items.words + (size_t)function[FUNCTION_HEAD] * ITEM_WORDS;
  head[ITEM_X] = saved;
  head[ITEM_Y] = leaf ? f->registers : 0;
  uint32_t end = places[f->length];
  if (leaf) {
    reuse_leaf_tag(plan, first, end);
  }
  if (!leaf && f->registers && f->registers <= 32 && f->length &&
      f->code[f->length - 1].op == ZX_OP_RETURN && f->result != ZX_RESULT_ASYNC &&
      guarded_path(plan, first, end)) {
    head[ITEM_Z] = end;
    plan->items.words[(size_t)end * ITEM_WORDS + ITEM_KIND] = KIND_RETRY;
  }
  /* Private and guarded paths have at most 32 slots and no safepoints. Keep the
   * initial void value wherever any path might read it before a write. */
  if (leaf || head[ITEM_Z]) {
    for (uint32_t r = 0; r < f->registers; r++) {
      if (!register_dead_after(f, 0, r)) {
        head[ITEM_DATA] |= 1u << r;
      }
    }
  }
  free(places);
  free(d.entry);
  free(d.facts);
  free(d.boxed);
}
#else
typedef int x86_dynamic_unused;
#endif
