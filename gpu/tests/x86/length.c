#include <stdio.h>
#include <ziran_value.h>

static void show_length(zx_value value) {
  printf("%d\n", (int)zxv_length(value));
}

static void check_copy(zx_value value, zx_value other) {
  if (zxv_value_type(value) == 4 && zxv_length(value) == 1) {
    other = value;
  }
  printf("%d %d %d\n", (int)zxv_length(other), (int)zxv_value_type(other),
         zxv_same(value, other));
}

static void check_index(zx_value array, unsigned slot) {
  zx_value item = zxv_get(array, zxv_number((double)(slot - 1u)));
  printf("%d %d\n", (int)zxv_value_type(item), zxv_same(item, zxv_number(42)));
}

/* The array proof applies to a copy, but not to a replacement or to the
 * other path entering the last read. */
static void guarded(zx_value value, zx_value replacement, int replace) {
  zx_value selected = replacement;
  if (zxv_value_type(value) == 4) {
    zx_value copy = value;
    value = replacement;
    printf("%d %d %d\n", (int)zxv_length(copy), (int)zxv_length(value),
           zxv_same(zxv_get(copy, zxv_number(0)), zxv_number(42)));
    if (!replace) {
      selected = copy;
    }
  }
  printf("%d %d\n", (int)zxv_length(selected), (int)zxv_value_type(selected));
}

int main(void) {
  zx_value a = zxv_array();
  show_length(a);
  zxv_append(a, zxv_number(42));
  guarded(a, __zxv_literal_string("changed"), 1);
  guarded(a, zxv_new_bytes(zxv_number(11)), 0);
  guarded(__zxv_literal_string("other"), __zxv_literal_string("join"), 0);
  check_index(a, 0);
  check_index(a, 1);
  check_index(a, 2);
  show_length(a);
  check_copy(a, __zxv_literal_string("other"));
  check_copy(__zxv_literal_string("text"), zxv_new_bytes(zxv_number(8)));
  zxv_set(a, zxv_number(100000), zxv_number(1));
  show_length(a);
  guarded(a, __zxv_literal_string("sparse"), 0);
  check_copy(a, a);
  check_copy(zxv_new_bytes(zxv_number(11)), zxv_new_bytes(zxv_number(19)));
  show_length(__zxv_literal_string("length"));
  show_length(zxv_new_bytes(zxv_number(17)));
  return 0;
}
