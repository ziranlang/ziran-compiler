/* Fibers that a program switches by number. */
#include <stdio.h>
#include <ziran.h>
#include <ziran_value.h>

#define COUNT 40

static zx_value fibers[COUNT];
static unsigned number[COUNT];
static int current, turns, total;

static int inner(int n) {
  int mine[8] = {n, n + 1};
  if (n > 0) {
    int below = inner(n - 1);
    return below + mine[1] - mine[0];
  }
  __c_fiber_yield();
  return mine[0];
}

static zx_value body(zx_value input) {
  (void)input;
  int me = current;
  number[me] = __c_fiber();
  printf(me ? "" : "first %d\n", number[me] == __c_fiber());
  for (int i = 0; i < me % 7; i++) {
    int depth = inner(me);
    total += depth - me + 1;
    turns++;
  }
  if (me == 13) {
    zxv_throw(zxv_number(13));
  }
  return zxv_undefined();
}

static zx_value go_on(void) {
  return zxv_number(__c_fiber_resume(number[current]));
}

int main(void) {
  printf("outside %u\n", __c_fiber());
  int numbered = 1, left = COUNT, raised = 0;
  for (current = 0; current < COUNT; current++) {
    fibers[current] = zxv_fiber_new(zxv_callback(body));
    zx_value pair = zxv_fiber_resume(fibers[current], zxv_undefined());
    numbered = numbered && number[current];
    if ((int)zxv_as_number(zxv_get(pair, zxv_number(0)))) {
      number[current] = 0;
      left--;
    }
  }
  while (numbered && left) {
    for (current = 0; current < COUNT; current++) {
      if (!number[current]) {
        continue;
      }
      zx_value pair = zxv_protect(zxv_callback(go_on));
      double value = zxv_as_number(zxv_get(pair, zxv_number(1)));
      if (!zxv_truth(zxv_get(pair, zxv_number(0)))) {
        raised = (int)value;
        value = 0;
      }
      if (value == 0) {
        number[current] = 0;
        left--;
      }
    }
  }
  printf("%d turns, %d, raised %d\n", turns, total, raised);
  return 0;
}
