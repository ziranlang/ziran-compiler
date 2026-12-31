/* Inlining record can put a global write in lookup. A function with that
 * write must stay managed even when its other branch just reads a dense slot. */
#include <stdio.h>
#include <ziran_value.h>

static int calls;

static zx_value record(zx_value value) {
  calls++;
  return value;
}

static zx_value lookup(zx_value array, zx_value key, zx_value other) {
  zx_value value = zxv_get(array, key);
  if (zxv_same(value, zxv_undefined())) {
    return record(other);
  }
  return value;
}

/* Keep this in the dynamic backend. Only an exact, in-range unsigned
 * conversion may reach the one-based read. */
static zx_value one_based(zx_value array, zx_value key) {
  if (zxv_value_type(key) == 1.0) {
    double index = zxv_as_number(key);
    if (index >= 1.0 && index <= zxv_length(array) &&
        (double)(unsigned)index == index) {
      return zxv_get(array, zxv_number((unsigned)index - 1));
    }
  }
  return zxv_undefined();
}

/* Carry an unsigned word through arithmetic, a repeated operand and a
 * branch join. The original value remains live on the other edge. */
static zx_value wrapped(zx_value array, zx_value key) {
  unsigned start = (unsigned)zxv_as_number(key);
  unsigned next = start + 1u;
  unsigned index = next * next;
  if (next > 1u) {
    index = start - 1u;
  }
  return zxv_get(array, zxv_number(index));
}

static zx_value number_at(zx_value array, zx_value key) {
  return zxv_number(zxv_as_number(zxv_get(array, key)));
}

/* The fixed key survives the loop. The second key changes on only one
 * predecessor of the join and must still be read on every iteration. */
static int read_loop(zx_value array, int change) {
  zx_value fixed = zxv_number(0), key = zxv_number(0);
  int sum = 0;
  for (int i = 0; i < 4; i++) {
    if (i == change) {
      key = zxv_number(1);
    }
    sum += (int)zxv_as_number(zxv_get(array, fixed));
    sum += (int)zxv_as_number(zxv_get(array, key));
  }
  return sum;
}

/* Use both the copied length and the original after a conditional update.
 * A repeated operand must be forwarded on both sides of the product. */
static double measured(zx_value array, double limit) {
  double length = zxv_length(array);
  double value = length;
  if (value < limit) {
    value = value * value;
  }
  return length - value;
}

int main(void) {
  zx_value a = zxv_array();
  zx_value zero = zxv_number(0), one = zxv_number(1), answer = zxv_number(42);
  zxv_append(a, answer);
  for (int i = 0; i < 100; i++) {
    if (!zxv_same(lookup(a, zero, one), answer) || !zxv_same(lookup(a, one, a), a) ||
        !zxv_same(number_at(a, zero), answer)) {
      return 1;
    }
  }
  zxv_append(a, one);
  zx_value get = zxv_callback(one_based), none = zxv_undefined();
  if (!zxv_same(zxv_call2(get, a, one), answer) ||
      !zxv_same(zxv_call2(get, a, zxv_number(2)), one) ||
      !zxv_same(zxv_call2(get, a, zxv_number(1.5)), none) ||
      !zxv_same(zxv_call2(get, a, zxv_number(3)), none) ||
      !zxv_same(zxv_call2(get, a, zero), none) ||
      !zxv_same(zxv_call2(get, a, zxv_boolean(1)), none)) {
    return 1;
  }
  zx_value wrap = zxv_callback(wrapped);
  if (!zxv_same(zxv_call2(wrap, a, zxv_number(4294967295.0)), answer) ||
      !zxv_same(zxv_call2(wrap, a, zero), one) ||
      !zxv_same(zxv_call2(wrap, a, one), answer) ||
      !zxv_same(zxv_call2(wrap, a, zxv_number(2)), one) ||
      !zxv_same(zxv_call2(wrap, a, zxv_number(4294967294.0)), none)) {
    return 1;
  }
  if (measured(a, 3) != -2 || measured(a, 2) != 0) {
    return 1;
  }
  if (read_loop(a, 2) != 254 || read_loop(a, 4) != 336 || read_loop(a, 0) != 172) {
    return 1;
  }
  printf("%d\n", calls);
  return calls != 100;
}
