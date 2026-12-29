function supply<A extends unknown[], B extends unknown[], R>(
  run: (...args: [...A, ...B]) => R,
  ...start: A
) {
  return (...end: B) => run(...start, ...end);
}

declare function render(n: number, s: string, flag?: boolean): string;

const nextStep = supply(render, 1);
nextStep(2);
nextStep("ok", 4);
nextStep();
supply(render, false);
supply(render, 1, "ok", true)(0);
