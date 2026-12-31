#include <math.h>
#include <stdio.h>
#include <ziran_value.h>

static zx_value identity(zx_value v) {
  return v;
}

static int unit(zx_value text, double index) {
  double n = zxv_char_code(text, index);
  return n == n ? (int)n : -1;
}

static void kinds(zx_value v) {
  printf("%d %d %d\n", zxv_is_bytes(v), zxv_is_closure(v), (int)zxv_result_type(v));
}

int main(void) {
  zx_value text = __zxv_literal_string("AΩ");
  zx_value bytes = zxv_bytes_from("\xff\0", 2);
  kinds(zxv_number(42));
  kinds(zxv_null());
  kinds(text);
  kinds(bytes);
  kinds(zxv_callback(identity));
  printf("%d %d %d %d\n", unit(text, -0.5), unit(text, 1.5), unit(bytes, 0),
         unit(bytes, 1));
  printf("%d %d %d %d %d %d\n", unit(text, -1), unit(text, 2), unit(text, NAN),
         unit(text, INFINITY), unit(text, 1e100), unit(__zxv_literal_string(""), 0));
  return 0;
}
