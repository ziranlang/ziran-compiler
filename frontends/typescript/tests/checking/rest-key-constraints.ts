type Dispatch<T> = {
  send<K extends keyof T = keyof T>(
    key: K,
    ...args: T[K] extends any[] ? T[K] : [T[K]]
  ): K;
};
declare const bus: Dispatch<{ reset: []; edit: [number]; save: string }>;
const result: "reset" = bus.send("reset");
bus.send<"reset">("reset");
bus.send("edit", 2);
bus.send("save", "ok");
declare const other: Dispatch<{ done: []; change: boolean }>;
other.send("done");
other.send("change", false);

declare function choose<L, R>(left: L, right: R): L | R;

declare function dispatch<A extends unknown[], R>(params: A, fn: (...args: A) => R): R;

declare const pair: [string, number];
const selection: string | number = dispatch(pair, choose);
type Duplicate<T extends [] | [string]> = [...T, ...T];
const doubled: Duplicate<[string]> = ["a", "b"];
