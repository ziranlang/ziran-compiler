#include <stdio.h>
#include <ziran_value.h>

static void show(zx_value value) {
  printf("%d %d\n", (int)zxv_value_type(value), (int)zxv_value_type(value));
}

static void compare(zx_value x, zx_value y) {
  printf("%d %d %d\n", zxv_same(x, x), zxv_same(x, y), zxv_same(y, x));
}

int main(void) {
  compare(zxv_undefined(), zxv_null());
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
