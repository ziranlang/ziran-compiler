declare class Brand {
  private hidden;
}

declare function first<T>(xs: T[]): T;

const bottom: never = first([]);
const copied: never = first(Array.from([]));

declare function combine<T>(left: T[], right: T[], op: (a: T, b: T) => T): T;

const sum: number = combine(Array.from([]), [2], (a, b) => a + b);
type Compare<T> = (x: T, y: T) => number;

declare function select<T>(xs: T[], fn: Compare<T>): T;

declare function numeric(x: number, y: number): number;

const selected: number = select([], numeric);

async function rows(items: number[]) {
  const pairs: [number, string][] = await Promise.all(
    items.map(async (item) => [item, String(item)])
  );
  const sync: [number, string][] = await Promise.all(
    items.map((item) => [item, String(item)])
  );
}

enum Flag {
  X,
  Y
}

declare function make<const T>(fn: () => T): T;

const member: Flag.X = make(() => {
  return Flag.X;
});
const text: "ok" = make(() => {
  return "ok";
});

declare function build<const T>(config: {
  [K in keyof T]: { get: () => T[K]; set: (value: T[K]) => void };
}): T;

const fields = build({
  x: {
    get: () => {
      return 10;
    },
    set: (x) => {
      const ten: 10 = x;
    }
  },
  z: {
    get: () => false,
    set: (x) => {
      const f: false = x;
    }
  }
});
const num: 10 = fields.x;
