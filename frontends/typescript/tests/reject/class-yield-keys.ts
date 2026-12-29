class InvalidKey {
  index() {
    return 1;
  }
  [this.index()]() {}
}

function* factory() {
  const Derived = class extends (yield) {};
  const Named = class {
    *[yield 1]() {}
  };
}
