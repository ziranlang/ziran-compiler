/* Host interfaces for a real generated typed CFG; all arithmetic runs in LLVM. */
#include <assert.h>
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
  int32_t tag;
  double number;
} Value;

typedef struct {
  void *base;
  Value globals[1];
} Memory;

static jmp_buf trap;
static unsigned trap_code, trap_line;

void zx_ir_typed_trap(Memory *mem, uint32_t code, uint32_t line, uint32_t id) {
  (void)id;
  (void)mem;
  trap_code = code;
  trap_line = line;
  longjmp(trap, 1);
}

void *zx_ir_typed_globals(Memory *mem, uint32_t module) {
  assert(module == 0);
  return mem->globals;
}

void zx_ir_missing_return(void) {
  abort();
}

uint32_t typed_fixture(uint32_t, Memory *, uint32_t, double, uint32_t);
uint32_t typed_divide_fixture(uint32_t, Memory *, uint32_t, uint32_t);
void typed_void(uint32_t, Memory *);
uint64_t typed_identity_5(uint32_t, Memory *, uint64_t);
float typed_identity_6(uint32_t, Memory *, float);
bool typed_identity_7(uint32_t, Memory *, bool);
double typed_identity_8(uint32_t, Memory *, double);

#ifdef TYPED_DENSE64
uint32_t typed_dense(uint32_t, Memory *, uint32_t);
#endif

int main(void) {
  uint32_t bytes[4] = {0};
  Memory mem = {.base = bytes, .globals = {{0, 10}}};
#ifdef TYPED_DENSE64
  assert(typed_dense(0, &mem, 7) == 2023);
  assert(typed_dense(0, &mem, 123) == 2139);
#endif
  for (uint32_t n = 1; n < 6; n++) {
    mem.globals[0].number = 10;
    assert(typed_fixture(0, &mem, n, 42.75, 1) == 3628852 + n);
    assert(bytes[0] == n && mem.globals[0].number == n);
  }
  assert(typed_divide_fixture(0, &mem, UINT32_C(0x80000000), UINT32_MAX) ==
         UINT32_C(0x80000000));
  assert(mem.globals[0].number == 0);
  assert(typed_divide_fixture(0, &mem, (uint32_t)-19, 3) == (uint32_t)-6);
  assert(mem.globals[0].number == UINT32_MAX);
  typed_void(0, &mem);
  assert(mem.globals[0].number == 17);
  assert(typed_identity_5(0, &mem, UINT64_C(0xfedcba9876543210)) ==
         UINT64_C(0xfedcba9876543210));
  assert(typed_identity_6(0, &mem, 3.25f) == 3.25f);
  assert(typed_identity_7(0, &mem, true) && !typed_identity_7(0, &mem, false));
  assert(signbit(typed_identity_8(0, &mem, -0.0)));
  assert(isnan(typed_identity_8(0, &mem, NAN)));
  for (unsigned test = 0; test < 5; test++) {
    mem.globals[0].number = 10;
    bytes[0] = 0;
    if (!setjmp(trap)) {
      if (test == 0) {
        typed_fixture(512, &mem, 3, 42, 1);
      } else if (test == 1) {
        typed_fixture(511, &mem, 3, 42, 1);
      } else if (test == 2) {
        typed_fixture(0, &mem, 3, NAN, 1);
      } else if (test == 3) {
        typed_fixture(0, &mem, 3, 42, 0);
      } else {
        typed_divide_fixture(0, &mem, 19, 0);
      }
      abort();
    }
    assert(trap_code == (test < 2 ? 0 : test == 2 ? 4 : 1));
    assert(trap_line == (test == 1 ? 88 : test == 2 ? 99 : test == 4 ? 111 : 77));
    assert(bytes[0] == (test == 2 || test == 3 ? 3 : 0));
  }
  puts("PASS typed regions: native loops/recursive calls/globals/memory, typed ABI and "
       "traps/depth");
}
