#include <stdio.h>
#include <ziran_value.h>

static zx_value callbacks[2];
static zx_value scalar;

static zx_value answer(zx_value context, zx_value args) {
  (void)args;
  return context;
}

static zx_value initialized[] = {zxv_bind(answer, zxv_number(41)),
                                 zxv_bind(answer, zxv_number(42))};
static zx_value earlier = zxv_bind(answer, zxv_number(43));
static zx_value copied[] = {earlier};
static zx_value copied_array[] = {initialized[1]};
static int sequence;

static int mark(int digit) {
  sequence = sequence * 10 + digit;
  return digit;
}

static int first = mark(1);
static int second = mark(2);
static zx_value untouched;
static int zero_type = zxv_value_type(untouched);

typedef struct {
  int before;
  zx_value values[3];
  double after;
} Mixed;

static Mixed mixed = {
    7, {zxv_number(3.5), zxv_boolean(1), zxv_bind(answer, zxv_number(44))}, 8.25};
static zx_value text = zxv_string("ready");

typedef struct {
  const char *name;
  zx_value (*function)(zx_value, zx_value);
} Entry;

static const Entry entries[] = {{"first", answer}, {"second", answer}};
static zx_value deferred[sizeof entries / sizeof entries[0]];
static int ready;

static zx_value bind(zx_value (*function)(zx_value, zx_value), int n) {
  return zxv_bind(function, zxv_number(n));
}

static void prepare(void) {
  if (ready) {
    return;
  }
  for (unsigned i = 0; i < sizeof entries / sizeof entries[0]; i++) {
    deferred[i] = bind(entries[i].function, 51 + i);
  }
  ready = 1;
}

static zx_value lookup(unsigned i) {
  prepare();
  return deferred[i];
}

static void zx_module_init(void) {
  prepare();
}

int main(void) {
  zx_value local = zxv_bind(answer, zxv_number(17));
  scalar = zxv_bind(answer, zxv_number(23));
  for (int i = 0; i < 2; i++) {
    callbacks[i] = zxv_bind(answer, zxv_number(31 + i));
  }
  printf("types %.0f %.0f %.0f %.0f\n", zxv_value_type(local), zxv_value_type(scalar),
         zxv_value_type(callbacks[0]), zxv_value_type(callbacks[1]));
  printf("calls %.0f %.0f %.0f %.0f\n", zxv_as_number(zxv_call0(local)),
         zxv_as_number(zxv_call0(scalar)), zxv_as_number(zxv_call0(callbacks[0])),
         zxv_as_number(zxv_call0(callbacks[1])));
  printf("initialized %.0f %.0f %.0f %.0f\n", zxv_value_type(initialized[0]),
         zxv_value_type(initialized[1]), zxv_as_number(zxv_call0(initialized[0])),
         zxv_as_number(zxv_call0(initialized[1])));
  printf("deferred %.0f %.0f %.0f %.0f\n", zxv_value_type(lookup(0)),
         zxv_value_type(lookup(1)), zxv_as_number(zxv_call0(lookup(0))),
         zxv_as_number(zxv_call0(lookup(1))));
  printf("copied %.0f %.0f %.0f %.0f\n", zxv_value_type(copied[0]),
         zxv_value_type(copied_array[0]), zxv_as_number(zxv_call0(copied[0])),
         zxv_as_number(zxv_call0(copied_array[0])));
  printf("mixed %d %.1f %.0f %.0f %.2f\n", mixed.before, zxv_as_number(mixed.values[0]),
         zxv_value_type(mixed.values[1]), zxv_as_number(zxv_call0(mixed.values[2])),
         mixed.after);
  printf("order %d %d %d zero %d text %d\n", first, second, sequence, zero_type,
         zxv_equal(text, zxv_string("ready")));
  /* Only the static table takes the addresses of these literals. */
  printf("names %s %s\n", entries[0].name, entries[1].name);
  return 0;
}
