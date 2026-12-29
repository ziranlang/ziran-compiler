interface Base {
  self: this;
}

interface Box<T extends Base> {
  item: T;
}

interface Other {
  size: number;
}

interface Bad extends Other {
  child: Box<this>;
}

class Counter {
  n = 1;
  use(this: this, m: number) {
    return this.n + m;
  }
  plain(this: void, m: number) {
    return m;
  }
}
const counter = new Counter();
counter.plain = counter.use;
const steps = {
  start() {
    return this.second();
  },
  second() {
    return this.last();
  },
  last(): number {
    return 1;
  }
};
const invalid: string = steps.start();
type Point = { x?: number; move(): void };
const point: Point = {
  move() {
    this.x = 1;
    this.y = 2;
  }
};

interface Task {
  then(this: { enabled: true }, cb: (n: number) => void): void;
}

async function wait(task: Task, either: Task | null) {
  await task;
  await either;
}

class Deferred<T> {
  constructor(readonly value: T) {}
  then<U>(this: Deferred<string>, accept: (value: string) => U): U {
    return accept(this.value);
  }
}

async function blocked(d: Deferred<number>) {
  await d;
}
