type Steps = [...((n: number) => void)[], (s: string) => void, (v: boolean) => void];

declare function applySteps(...steps: Steps): void;

applySteps(
  (s) => s.toUpperCase(),
  (b) => !b
);
applySteps(
  (n) => n.toFixed(),
  (n) => n.toFixed(),
  (s) => s.toUpperCase(),
  (b) => !b
);
const steps: Steps = [
  (n) => n.toFixed(),
  (n) => n.toFixed(),
  (s) => s.toUpperCase(),
  (b) => !b
];
const emptyPrefix: Steps = [(s) => s.toUpperCase(), (b) => !b];

declare function select<S extends ((state: { id: number }) => unknown)[]>(
  ...args: [...S, (x: any) => any]
): void;

select(
  (x) => x.id,
  (y) => y.id,
  (z) => z.extra
);

declare function collect<T extends unknown[]>(...args: [...T, boolean]): T;

const pair: [string, number] = collect("hello", 8, true);
declare const suffix: [(s: string) => void, (v: boolean) => void];
applySteps(...suffix);
