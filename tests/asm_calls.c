/* Check both storage paths at the exact capacity boundary. */
#include "../../../modules/asm/ziran_asm.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void zx_error(const char *message) {
  (void)message;
  abort();
}

#include "../codegen/asm_calls.h"

int main(void) {
  const ZiranAsmStep64 input[] = {{.op = ZIRAN_ASM_CALL, .operand = 3, .line = 7},
                                  {.op = ZIRAN_ASM_CALL, .operand = 0, .line = 8},
                                  asm_branch(16, 3, 91),
                                  {.op = ZIRAN_ASM_RETURN}};

  enum { N = 4, TOTAL = 14 };

  for (size_t capacity = TOTAL - 1; capacity <= TOTAL + 1; ++capacity) {
    ZiranAsmStep64 buffer[TOTAL + 1] = {0};
    memcpy(buffer, input, sizeof input);
    buffer[TOTAL].line = UINT32_MAX;
    size_t length = 0;
    ZiranAsmStep64 *s = asm_expand_calls(buffer, N, 2, &length, buffer, capacity);
    assert(length == TOTAL && (s == buffer) == (capacity >= TOTAL));
    assert(buffer[TOTAL].line == UINT32_MAX);
    assert(s[0].op == ZIRAN_ASM_PUSH && s[0].operand == 1 && s[0].line == 7);
    assert(s[1].op == ZIRAN_ASM_JUMP && s[1].operand == 5);
    assert(s[2].op == ZIRAN_ASM_PUSH && s[2].operand == 2 && s[2].line == 8);
    assert(s[3].op == ZIRAN_ASM_JUMP && s[3].operand == 0);
    assert(s[4].operand == ((UINT64_C(91) << 32) | 5));
    assert(s[5].operand == 7 && s[7].condition == ASM_STACK_EMPTY);
    assert(s[9].condition == ASM_TOKEN_ABOVE && s[10].operand == 2 &&
           s[11].operand == 4);
    assert(s[12].op == ASM_BAD_TOKEN && s[13].op == ZIRAN_ASM_RETURN);
    if (s != buffer) {
      assert(!memcmp(buffer, input, sizeof input));
      free(s);
    }
  }
  return 0;
}
