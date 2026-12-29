type Pair = ["s", (x: string) => void] | ["n", (x: number) => void];
type Executor = { run(...pair: Pair): Generator<number> };
const h: Executor = {
  *run(kind, cb) {
    if (kind === "s") {
      cb(1);
    } else {
      cb("bad");
    }
  }
};

interface InvalidEvents {
  a: [number];
  b: boolean;
}

declare function invalid<K extends keyof InvalidEvents>(
  f: (...args: InvalidEvents[K]) => void
): void;
