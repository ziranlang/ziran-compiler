interface Point {
  x: number;
}

interface Label {
  text: string;
}

declare const point: Point;
declare const label: Label;
declare const matcher: {
  [Symbol.hasInstance](item: Point): number;
  [Symbol.hasInstance](item: Label): boolean;
};
label instanceof matcher;

declare const generic: { [Symbol.hasInstance]<T extends Point>(item: T): true };
point instanceof generic;

declare const restMatcher: { [Symbol.hasInstance](...items: Point[]): boolean };
point instanceof restMatcher;

declare const guard: { [Symbol.hasInstance](item: unknown): item is Label };

function read(item: unknown) {
  if (item instanceof guard) {
    return item.text;
  }
}
