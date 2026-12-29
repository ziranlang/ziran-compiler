// TS2322
type Ctor<T> = new (...args: any[]) => T;

function add<T extends Ctor<{}>>(Base: T): Ctor<{ tag: string }> & T {
  return class {
    tag = "x";
  };
}
