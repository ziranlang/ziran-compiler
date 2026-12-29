// TS2322
type Cell<T> = { value: T };
type Cells<T> = { [P in keyof T]: Cell<T[P]> };

declare function unwrap<T>(cells: Cells<T>): T;

declare const many: Cell<number>[];
const wrong: string = unwrap(many)[0];
