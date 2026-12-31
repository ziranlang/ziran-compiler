#include <stdio.h>
#include <ziran_value.h>

static zx_value select_value(zx_value first, zx_value second) {
  if (zxv_value_type(first) == 0) {
    return second;
  }
  return first;
}

int main(void) {
  zx_value list = zxv_array();
  zx_value text = __zxv_literal_string("leaf");
  printf("%d %d %d\n", zxv_same(select_value(zxv_undefined(), list), list),
         zxv_same(select_value(text, list), text),
         zxv_same(select_value(zxv_boolean(0), text), zxv_boolean(0)));
  return 0;
}
