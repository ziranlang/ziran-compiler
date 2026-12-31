#include <stdio.h>
#include <ziran_value.h>

static zx_value select_value(zx_value first, zx_value second) {
  if (zxv_value_type(first) == 0) {
    return second;
  }
  return first;
}

static zx_value second_value(zx_value first, zx_value second) {
  (void)first;
  return second;
}

/* Keep the same call site as the selected closure and argument types change. */
static zx_value dispatch(zx_value fn, zx_value first, zx_value second) {
  first = zxv_call2(fn, first, second);
  return first;
}

static zx_value pick(zx_value a, zx_value b, zx_value c) {
  return zxv_same(a, b) ? c : b;
}

static void arguments(zx_value a, zx_value b, zx_value c) {
  zx_value result = pick(a, b, c);
  zx_value saved = a;
  a = c;
  c = b;
  printf("%d %d\n", zxv_same(pick(a, c, saved), b), zxv_same(saved, a));
  c = a;
  a = saved;
  printf("%d %d %d\n", zxv_same(result, b), zxv_same(pick(c, b, a), b),
         zxv_same(pick(a, a, c), c));
}

int main(void) {
  zx_value list = zxv_array();
  zx_value text = __zxv_literal_string("leaf");
  zx_value select = zxv_callback(select_value), second = zxv_callback(second_value);
  if (!zxv_same(dispatch(select, list, text), list) ||
      !zxv_same(dispatch(second, list, text), text) ||
      !zxv_same(dispatch(select, zxv_undefined(), list), list) ||
      !zxv_same(zxv_call1(second, text), zxv_undefined()) ||
      !zxv_same(zxv_call3(select, text, list, second), text)) {
    return 1;
  }
  arguments(list, text, zxv_number(3));
  printf("%d %d %d\n", zxv_same(select_value(zxv_undefined(), list), list),
         zxv_same(select_value(text, list), text),
         zxv_same(select_value(zxv_boolean(0), text), zxv_boolean(0)));
  return 0;
}
