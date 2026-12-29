const check: (value: unknown) => asserts value = (value) => {};

function required(value?: string) {
  check(value);
  return value.length;
}
