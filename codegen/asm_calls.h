#ifndef ZIRAN_ASM_CALLS_H
#define ZIRAN_ASM_CALLS_H

/* Expand local calls before computing liveness. Each call pushes the same
 * one-based continuation number as the portable assembler. All returns
 * share one pop and a continuation table or a balanced search. Synthetic
 * branches leave flags intact.
 * Their high operand word holds the pivot, the low word the target index. */
enum { ASM_STACK_EMPTY = 17, ASM_POP_TOKEN, ASM_TOKEN_ABOVE };

enum { ASM_BAD_TOKEN = 254, ASM_FALL_OFF };

static inline ZiranAsmStep64 asm_branch(unsigned condition, uint32_t target,
                                        uint32_t pivot) {
  return (ZiranAsmStep64){.op = ZIRAN_ASM_JUMP,
                          .condition = condition,
                          .operand = ((uint64_t)pivot << 32) | target};
}

static inline uint32_t asm_dispatch(ZiranAsmStep64 *steps, uint32_t at,
                                    const uint32_t *targets, uint32_t lo, uint32_t hi) {
  if (lo == hi) {
    steps[at] = asm_branch(16, targets[lo], 0);
    return at + 1;
  }
  uint32_t mid = lo + (hi - lo) / 2;
  uint32_t right = asm_dispatch(steps, at + 1, targets, lo, mid);
  steps[at] = asm_branch(ASM_TOKEN_ABOVE, right, mid);
  return asm_dispatch(steps, right, targets, mid + 1, hi);
}

static inline ZiranAsmStep64 *asm_expand_calls(const ZiranAsmStep64 *s, size_t n,
                                               uint32_t calls, size_t *length,
                                               ZiranAsmStep64 *buffer, size_t capacity,
                                               uint32_t **continuations) {
  /* One extra push per call, a fallthrough guard, stack test and pop,
   * a trap and a final return. Only the plain layout needs the additional
   * calls-1 splits and one jump per leaf. Compact uses the target IDs directly. */
  uint64_t total = (uint64_t)n + calls + 5;
  if (!continuations) {
    total += 2ULL * calls - 1;
  }
  if (total > UINT32_MAX || total > SIZE_MAX / sizeof *s) {
    zx_error("assembly call graph too large");
  }
  ZiranAsmStep64 *steps = total <= capacity ? buffer : malloc(total * sizeof *steps);
  uint32_t *offset = malloc(n * sizeof *offset);
  uint32_t *targets = malloc((calls + 1) * sizeof *targets);
  if (!steps || !offset || !targets) {
    zx_error("cannot allocate assembly call graph");
  }
  uint32_t at = 0;
  for (size_t i = 0; i < n; i++) {
    offset[i] = at++;
    at += s[i].op == ZIRAN_ASM_CALL;
  }
  int process = s[0].op == ZIRAN_ASM_JUMP && s[0].reg == ZIRAN_ASM_PROCESS_ENTRY;
  uint32_t dispatch = at + 1;
  /* Every mapped index is at or above its source. Visit backwards and
   * snapshot each record before writing, including a call at index zero.
   * Its ordinal is one plus the number of preceding inserted pushes. */
  for (size_t i = n; i-- > 0;) {
    uint32_t j = offset[i];
    ZiranAsmStep64 step = s[i];
    if (step.op == ZIRAN_ASM_CALL) {
      uint32_t site = j - (uint32_t)i + 1;
      targets[site] = j + 2;
      steps[j + 1] = asm_branch(16, offset[step.operand], 0);
      step = (ZiranAsmStep64){.op = ZIRAN_ASM_PUSH,
                              .reg = ZIRAN_ASM_IMMEDIATE,
                              .operand = site,
                              .condition = process,
                              .width = 64,
                              .line = step.line};
    } else if (step.op == ZIRAN_ASM_RETURN) {
      step = asm_branch(16, dispatch, 0);
    } else if (step.op == ZIRAN_ASM_JUMP) {
      step.operand =
          (step.operand & (UINT64_MAX << 32)) | offset[(uint32_t)step.operand];
    }
    steps[j] = step;
  }
  steps[at++] = (ZiranAsmStep64){.op = ASM_FALL_OFF};
  steps[at] = asm_branch(ASM_STACK_EMPTY, total - 1, 0);
  steps[at++].reg = process;
  steps[at++] = asm_branch(ASM_POP_TOKEN, total - 2, calls);
  if (continuations) {
    *continuations = targets;
  } else {
    at = asm_dispatch(steps, at, targets, 1, calls);
    free(targets);
  }
  steps[at++] = (ZiranAsmStep64){.op = ASM_BAD_TOKEN};
  steps[at++] = (ZiranAsmStep64){.op = ZIRAN_ASM_RETURN};
  free(offset);
  *length = at;
  return steps;
}
#endif
