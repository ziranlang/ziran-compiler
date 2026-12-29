type Dispatch<T> = {
  send<K extends keyof T>(key: K, ...args: T[K] extends any[] ? T[K] : [T[K]]): K;
};
declare const bus: Dispatch<{ reset: []; edit: [number]; save: string }>;
bus.send("reset", 1);
bus.send("edit", "bad");
bus.send("save", 3);

declare function choose<L, R>(left: L, right: R): L | R;

declare function dispatch<A extends unknown[], R>(params: A, fn: (...args: A) => R): R;

declare const pair: [string, number];
const selection: boolean = dispatch(pair, choose);
type Invalid<T extends number | [string]> = [...T, boolean];
