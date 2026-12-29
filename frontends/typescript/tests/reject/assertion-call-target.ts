const check = (value: unknown): asserts value => {};
check(true);
const checks = [check];
checks[0](true);
