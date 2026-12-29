type Labels = { a: "id"; b: "id" };
type Invalid<K extends "a" | "missing"> = { [P in Labels[K]]: true }[K];
