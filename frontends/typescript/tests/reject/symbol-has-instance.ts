interface Point {
  x: number;
}

interface Label {
  text: string;
}

declare const point: Point;
declare const label: Label;
declare const bad: { [Symbol.hasInstance](item: Point): number };
label instanceof bad;

declare const noArg: { [Symbol.hasInstance](): boolean };
declare const twoArgs: { [Symbol.hasInstance](a: Point, b: Point): boolean };
point instanceof noArg;
point instanceof twoArgs;

declare const matcher: {
  [Symbol.hasInstance](item: Point): number;
  [Symbol.hasInstance](item: Label): boolean;
};
point instanceof matcher;

declare const constrained: { [Symbol.hasInstance]<T extends Point>(item: T): boolean };
label instanceof constrained;
declare const either:
  | { [Symbol.hasInstance](item: Point): boolean }
  | { [Symbol.hasInstance](item: Label): boolean };
point instanceof either;

declare const receiver: { [Symbol.hasInstance](this: Point, item: unknown): boolean };
point instanceof receiver;
