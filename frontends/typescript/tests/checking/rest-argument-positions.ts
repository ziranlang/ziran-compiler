declare function sequence<A extends unknown[]>(...args: A): A;

const values: [number, string, boolean] = sequence(3, "yes", true);
const empty: [] = sequence();

declare function invoke<A extends unknown[], R>(fn: (...args: A) => R, ...args: A): R;

const label: string = invoke((n, s) => n + s, 1, "x");

declare function visit<T, A extends ((x: T) => any)[]>(item: T, ...callbacks: A): A;

visit(
  1,
  (n) => n + 2,
  (n) => n.toFixed()
);
