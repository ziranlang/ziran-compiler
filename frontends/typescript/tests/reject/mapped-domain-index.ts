// TS2536
type Table = { a: "a"; b: "a" };
type Keys<K extends keyof Table> = { [P in Table[K]]: true };
type Bad<K extends "a" | "b"> = Keys<K>[K];
