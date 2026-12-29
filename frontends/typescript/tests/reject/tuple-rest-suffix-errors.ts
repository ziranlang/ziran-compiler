type Steps = [...((n: number) => void)[], (s: string) => void];

declare function runSteps(...steps: Steps): void;

runSteps();
runSteps(
  (x) => x.bad,
  (y) => y.bad,
  (z) => z.bad
);
const missing: Steps = [];
const bad: Steps = [(x) => x.bad, (y) => y.bad];
