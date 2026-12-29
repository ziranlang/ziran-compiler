class Collision {
  value() {}
  get value() {
    return undefined;
  }
  set value(input: number) {}
}
class SymbolCollision {
  [Symbol.toPrimitive]() {}
  get [Symbol.toPrimitive]() {
    return undefined;
  }
  set [Symbol.toPrimitive](input: number) {}
}
class Pair {
  get value() {
    return undefined;
  }
  set value(input: number) {}
}
