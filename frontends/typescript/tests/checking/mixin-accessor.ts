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
class Reader {
  get value() {
    return 2;
  }
}
class Field extends mix(Writer) {
  value = 3;
}
class Accessor extends mix(Reader) {
  get value() {
    return 4;
  }
}
