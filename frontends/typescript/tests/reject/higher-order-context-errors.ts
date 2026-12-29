type Box<T> = { value: T };

declare function compose<A, B, C>(first: (a: A) => B, second: (b: B) => C): (a: A) => C;

declare function unbox<T>(x: Box<T>): T;

declare function first<T>(x: T[]): T;

const mapEach =
  <A, B>(fn: (a: A) => B) =>
  (values: A[]) =>
    values.map(fn);
const mismatch: (items: number[]) => string[] = mapEach((v: string) => v);
const wrong: <T>(a: Box<T[]>) => string = compose(unbox, first);
