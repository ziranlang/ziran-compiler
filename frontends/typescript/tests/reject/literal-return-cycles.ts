const group = {
  first() {
    return this.missing.one;
  },
  second: function () {
    return this.missing.two;
  },
  third() {
    this.missing;
    return this.missing.three;
  },
  checked(): string {
    return this.missing.four;
  },
  value() {
    return this.field;
  },
  field: 42
};
const independent = {
  read() {
    return this.absent;
  }
};
const tools = {};
const calls = {
  one() {
    return this.a;
  },
  two() {
    return this.b;
  },
  later(n: number) {
    return tools.f(n, this.c);
  },
  explicit(): number {
    return tools.f(1, this.c);
  }
};
const valid = {
  read() {
    return this.name;
  },
  name: "ok"
};
const wrong: number = valid.read();
const narrowed = {
  read() {
    if ("extra" in this) {
      return this.extra;
    }
    return undefined;
  }
};
const expanded = {
  firstMethodWithAnIntentionallyLongNameForDisplayingTheReceiverTypeInErrors() {
    return this.a;
  },
  secondMethodWithAnIntentionallyLongNameForDisplayingTheReceiverTypeInErrors() {
    return this.b;
  },
  omitted(): any {
    return this.c;
  },
  next(n: number) {
    return tools.g(n, this.d);
  },
  another(n: number) {
    return tools.h(n, this.e);
  },
  middle(n: number) {
    return tools.i(n, this.f);
  },
  last() {
    return this.end;
  }
};
