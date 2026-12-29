type Box<T> = { value: T };

declare function compose<A, B, C>(first: (a: A) => B, second: (b: B) => C): (a: A) => C;

declare function unbox<T>(x: Box<T>): T;

declare function first<T>(x: T[]): T;

const good: <T>(a: Box<T[]>) => T = compose(unbox, first);
const inline: <T>(a: Box<T[]>) => T = compose(
  (x) => unbox(x),
  (y) => first(y)
);
const mapEach =
  <A, B>(fn: (a: A) => B) =>
  (values: A[]) =>
    values.map(fn);
const lengths: (items: string[]) => number[] = mapEach((s) => s.length);
const arrays: <T>(items: T[]) => T[][] = mapEach((x) => [x]);
