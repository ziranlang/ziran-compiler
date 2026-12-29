// TS2611
function mix<T extends new (...args: any[]) => {}>(Base: T) {
  return class extends Base {
    get value() {
      return 1;
    }
  };
}

class Writer {
  set value(n: number) {}
}
class Derived extends mix(Writer) {
  get value() {
    return 2;
  }
}
