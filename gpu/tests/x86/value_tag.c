#include <stdio.h>
#include <ziran_value.h>

static void show(zx_value value) {
  printf("%d %d\n", (int)zxv_value_type(value), (int)zxv_value_type(value));
}

int main(void) {
  show(zxv_undefined());
  show(zxv_null());
  show(zxv_number(-1.5));
  show(zxv_boolean(0));
  show(__zxv_literal_string("tag"));
  show(zxv_array());
  return 0;
}
