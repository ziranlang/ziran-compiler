// TS2322
type Ctor<T> = new (...args: any[]) => T;

function add<T extends Ctor<{}>>(Base: T): T & Ctor<{ tag: string }> {
  return class extends Base {
    tag = 1;
  };
}
