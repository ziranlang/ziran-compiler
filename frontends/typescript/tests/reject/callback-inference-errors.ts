declare class Brand {
  private hidden;
  protected visible;
}

declare function first<T>(xs: T[]): T;

const typed: string = first(Array.from<number>([]));
const unknownItem: number = first([] as unknown[]);
type Compare<T> = (x: T, y: T) => number;

declare function select<T>(xs: T[], fn: Compare<T>): T;

declare function numeric(x: number, y: number): number;

const incompatible: string = select([], numeric);

async function rows(items: number[]) {
  const invalid: [number, string][] = await Promise.all(
    items.map(async (item) => [item, item])
  );
}

declare function make<const T>(fn: () => T): T;

const wrong: "no" = make(() => "ok");

declare function build<const T>(config: {
  [K in keyof T]: { get: () => T[K]; set: (value: T[K]) => void };
}): T;

const cfg = build({
  n: {
    get: () => "text",
    set: (x) => {
      const bad: number = x;
    }
  }
});
