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

static void scalar(zx_value value) {
  int live = zxv_same(value, zxv_number(1));
  if (zxv_same(zxv_boolean(1), value)) {
    printf("true ");
  }
  printf("%d %d %d %d\n", live, zxv_same(zxv_number(-0.0), value),
         zxv_same(value, zxv_number(NAN)), zxv_same(value, zxv_boolean(0)));
}

static void numbers(double x, double y) {
  printf("%d %d %d\n", zxv_same(zxv_number(x), zxv_number(y)),
         zxv_same(zxv_boolean(x < y), zxv_boolean(1)),
         zxv_same(zxv_number(x), zxv_boolean(0)));
}

int main(void) {
  numbers(0.0, -0.0);
  numbers(1.0, 2.0);
  numbers(INFINITY, INFINITY);
  numbers(NAN, NAN);
  scalar(zxv_number(1));
  scalar(zxv_number(0));
  scalar(zxv_number(NAN));
  scalar(zxv_boolean(1));
  scalar(zxv_boolean(0));
  scalar(zxv_null());
  scalar(__zxv_literal_string("1"));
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
