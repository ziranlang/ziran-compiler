function supply<A extends unknown[], B extends unknown[], R>(
  run: (...args: [...A, ...B]) => R,
  ...start: A
) {
  return (...end: B) => run(...start, ...end);
}

declare function render(n: number, s: string, flag?: boolean): string;

const nextStep = supply(render, 1);
const text: string = nextStep("ok");
nextStep("ok", true);
supply(render)(1, "ok");
supply(render, 1, "ok", false)();

declare function logAll(n: number, ...labels: string[]): void;

supply(logAll, 2, "first")("second", "third");

declare function both<A extends unknown[], B extends unknown[]>(
  fn: (...args: [...A, ...B]) => void,
  a: [...A],
  b: [...B]
): void;

both(render, [2], ["ok", true]);
both(render, [2, "ok"], [true]);
