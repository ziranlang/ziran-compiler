// TS2610
function mix<T extends new (...args: any[]) => {}>(Base: T) {
  return class extends Base {
    get value() {
      return 1;
    }
  };
}

class Reader {
  get value() {
    return 2;
  }
}
class Derived extends mix(Reader) {
  value = 3;
}
