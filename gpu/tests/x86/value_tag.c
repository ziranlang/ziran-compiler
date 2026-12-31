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

/* Each equality proves the tag only on its true edge. A replacement on
 * the other edge must still be checked after the paths join. */
static int guarded(zx_value value, zx_value other) {
  if ((int)zxv_value_type(value) == 1) {
    return zxv_as_number(value) > 0 ? 11 : 12;
  }
  if ((int)zxv_value_type(value) == 2) {
    return zxv_same(value, zxv_boolean(1)) ? 21 : 22;
  }
  if ((int)zxv_value_type(value) == 3) {
    return (int)zxv_char_code(value, 0);
  }
  return zxv_same(value, other) ? 41 : 42;
}

static int numeric_tag(zx_value value) {
  double tag = zxv_value_type(value);
  if (tag == 1.0) {
    return zxv_as_number(value) > 0 ? 1 : -1;
  }
  if (2.0 == tag) {
    return 2;
  }
  return tag != 0.5 && tag != 4294967296.0 && tag != -0.0 ? 3 : 0;
}

static int joined(zx_value value, zx_value other) {
  if ((int)zxv_value_type(value) == 1) {
    if (zxv_as_number(value) < 0) {
      value = other;
    }
  }
  return zxv_same(value, zxv_number(1));
}

/* Repeated comparisons can read the original tag across forward edges.
 * Replacing either the receiver or the saved tag breaks that equivalence. */
static zx_value classify(zx_value value) {
  int tag = (int)zxv_value_type(value);
  if (tag == 2) {
    return value;
  }
  return zxv_boolean(tag != 0 && tag != 7);
}

/* Comparing the tag directly must preserve a later numeric use. */
static zx_value saved_tag(zx_value value) {
  int tag = (int)zxv_value_type(value);
  if (tag == 2) {
    return value;
  }
  return tag == 0 ? zxv_number(-1) : zxv_number(tag);
}

static zx_value change_receiver(zx_value value, zx_value other) {
  int tag = (int)zxv_value_type(value);
  if (tag == 2) {
    value = other;
  }
  return tag == 0 ? zxv_number(3) : value;
}

static zx_value change_tag(zx_value value, zx_value other) {
  int tag = (int)zxv_value_type(value);
  if (tag == 2) {
    tag = (int)zxv_value_type(other);
  }
  return tag == 0 ? zxv_number(3) : value;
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

/* Keep the small functions as callbacks so the frontend cannot inline
 * their comparisons into the caller. */
static zx_value is_zero(zx_value value) {
  return zxv_boolean(zxv_same(value, zxv_number(-0.0)));
}

static zx_value is_true(zx_value value) {
  return zxv_boolean(zxv_same(zxv_boolean(1), value));
}

static void scalar(zx_value value) {
  printf("%d %d ", zxv_same(zxv_call1(zxv_callback(is_zero), value), zxv_boolean(1)),
         zxv_same(zxv_call1(zxv_callback(is_true), value), zxv_boolean(1)));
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
  zx_value one = zxv_number(1), yes = zxv_boolean(1), negative = zxv_number(-1);
  if (numeric_tag(one) != 1 || numeric_tag(negative) != -1 || numeric_tag(yes) != 2 ||
      numeric_tag(zxv_null()) != 3 || numeric_tag(zxv_undefined()) != 0) {
    return 1;
  }
  if (guarded(one, yes) != 11 || guarded(negative, yes) != 12 ||
      guarded(yes, one) != 21 || guarded(zxv_boolean(0), one) != 22 ||
      guarded(__zxv_literal_string("A"), one) != 65 ||
      guarded(zxv_null(), zxv_null()) != 41 || guarded(zxv_array(), yes) != 42 ||
      joined(negative, yes) || !joined(negative, one) || joined(yes, one) ||
      !joined(one, yes)) {
    return 1;
  }
  zx_value test = zxv_callback(classify), no = zxv_boolean(0), none = zxv_undefined();
  if (!zxv_same(zxv_call1(test, yes), yes) || !zxv_same(zxv_call1(test, no), no) ||
      !zxv_same(zxv_call1(test, none), no) ||
      !zxv_same(zxv_call1(test, zxv_null()), no) ||
      !zxv_same(zxv_call1(test, zxv_number(0)), yes) ||
      !zxv_same(zxv_call1(zxv_callback(saved_tag), zxv_null()), zxv_number(7)) ||
      !zxv_same(zxv_call1(zxv_callback(saved_tag), none), zxv_number(-1)) ||
      !zxv_same(zxv_call2(zxv_callback(change_receiver), yes, none), none) ||
      !zxv_same(zxv_call2(zxv_callback(change_tag), yes, none), zxv_number(3))) {
    return 1;
  }
  numbers(0.0, -0.0);
  numbers(1.0, 2.0);
  numbers(INFINITY, INFINITY);
  numbers(NAN, NAN);
  scalar(zxv_number(1));
  scalar(zxv_number(0));
  scalar(zxv_number(-0.0));
  scalar(zxv_number(INFINITY));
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
