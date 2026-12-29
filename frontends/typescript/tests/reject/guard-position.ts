// TS2322
declare function isFirst(a: unknown, b: unknown): a is string;

const isSecond: (a: unknown, b: unknown) => b is string = isFirst;
