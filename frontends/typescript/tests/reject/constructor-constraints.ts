// TS2797
function mix<T extends abstract new (...args: any[]) => object>(Base: T) {
  class Derived extends Base {}
  return Derived;
}
