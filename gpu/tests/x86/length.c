#include <stdio.h>
#include <ziran_value.h>

static void show_length(zx_value value) {
  printf("%d\n", (int)zxv_length(value));
}

int main(void) {
  zx_value a = zxv_array();
  show_length(a);
  zxv_append(a, zxv_number(42));
  show_length(a);
  zxv_set(a, zxv_number(100000), zxv_number(1));
  show_length(a);
  show_length(__zxv_literal_string("length"));
  show_length(zxv_new_bytes(zxv_number(17)));
  return 0;
}
