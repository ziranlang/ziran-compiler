type Pair = ["s", (x: string) => void] | ["n", (x: number) => void];
type Executor = { run(...pair: Pair): Generator<number> };
const g: Executor = {
  *run(kind, cb) {
    if (kind === "s") {
      cb("ok");
    } else {
      cb(1);
    }
  }
};
type Run = <T extends ["s", string] | ["n", number]>(...pair: T) => void;
const run: Run = (kind, value) => {
  if (kind === "s") {
    value.toUpperCase();
  } else {
    value.toFixed();
  }
};

interface Events {
  a: [number];
  b: [string, boolean];
}

declare function on<K extends keyof Events>(
  event: K,
  f: (...args: Events[K]) => void
): void;

interface Missing {
  empty: true;
}

interface Found<T> {
  value: T;
}

type Maybe<T> = Found<T> | Missing;

declare function isFound<T>(v: Maybe<T>): v is Found<T>;

function wrap<T>(value: T) {
  return { value };
}

function repeat<T>(make: () => T, flag: boolean) {
  let state: Maybe<T> = { empty: true };
  while (flag) {
    state = wrap(isFound(state) ? state.value : make());
  }
}
