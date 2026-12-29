interface Base {
  self: this;
}

interface Box<T extends Base> {
  item: T;
}

interface Derived extends Base {
  child: Box<this>;
  size: number;
}

declare const tree: Derived;
const size: number = tree.child.item.size;
class Counter {
  n = 1;
  use(this: this, m: number) {
    return this.n + m;
  }
  plain(this: void, m: number) {
    return m;
  }
  implicit(m: number) {
    return this.n + m;
  }
}
const counter = new Counter();
counter.plain = counter.implicit;
counter.use = counter.plain;
const steps = {
  start() {
    return this.second(2);
  },
  second(n: number) {
    return this.last(n);
  },
  last(n: number): number {
    return n ? this.second(n - 1) : 0;
  }
};
const valid: number = steps.start();
type Point = { x?: number; move(): void };
const point: Point | null = {
  move() {
    if (this.x) {
      this.x += 1;
    }
  }
};

interface Task {
  then(this: { enabled: true }, cb: (n: number) => void): void;
}

async function wait(ready: Task & { enabled: true }) {
  await ready;
}

class Deferred<T> {
  constructor(readonly value: T) {}
  then<U>(this: Deferred<string>, accept: (value: string) => U): U {
    return accept(this.value);
  }
}

async function allowed(d: Deferred<string>) {
  await d;
}
