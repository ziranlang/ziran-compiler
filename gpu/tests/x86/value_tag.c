#include <math.h>
#include <stdio.h>
#include <ziran_value.h>

static int choose(zx_value value) {
  int tag = (int)zxv_value_type(value);
  if (tag == 2) {
    return tag + 10;
  }
  return tag;
}

static void show(zx_value value) {
  int result = (int)zxv_result_type(value);
  printf("%d %d %u\n", choose(value), result, (unsigned)result);
  printf("%d %d\n", (int)zxv_value_type(value), (int)zxv_value_type(value));
  int live = (int)zxv_value_type(value);
  printf("%d %d %d %d %d\n", (int)zxv_value_type(value) == 4,
         (int)zxv_value_type(value) < 3, (int)zxv_value_type(value) >= 1, live != 0,
         live);
}

static void compare(zx_value x, zx_value y) {
  if (zxv_same(x, y)) {
    printf("match ");
  } else {
    printf("different ");
  }
  int live = zxv_same(x, y);
  if (live) {
    printf("%d ", live);
  }
  printf("%d %d %d\n", zxv_same(x, x), zxv_same(x, y), zxv_same(y, x));
}

int main(void) {
  compare(zxv_undefined(), zxv_null());
  compare(zxv_null(), zxv_null());
  compare(zxv_boolean(1), zxv_boolean(0));
  compare(zxv_number(NAN), zxv_number(NAN));
  compare(zxv_number(INFINITY), zxv_number(-INFINITY));
  compare(zxv_number(-0.0), zxv_number(0.0));
  compare(zxv_number(1.0), zxv_boolean(1));
  compare(zxv_array(), zxv_array());
  compare(__zxv_literal_string("same"), __zxv_literal_string("same"));
  compare(__zxv_literal_string("before"), __zxv_literal_string("after"));
  show(zxv_undefined());
  show(zxv_null());
  show(zxv_number(-1.5));
  show(zxv_boolean(0));
  show(__zxv_literal_string("tag"));
  show(zxv_array());
  return 0;
}
