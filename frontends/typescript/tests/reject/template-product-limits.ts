type Misplaced = `${infer Part}`;
type Digit = 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9;
type PairDigits = `${Digit}${Digit}`;
type Small = `${PairDigits}${Digit}`;
type Large = `${PairDigits}${PairDigits}${Digit}`;
type Slot = [0] | [1] | [2] | [3] | [4] | [5] | [6] | [7] | [8] | [9];
type LargeTuple = [...Slot, ...Slot, ...Slot, ...Slot, ...Slot];
type Field<K extends string> = { [D in Digit]: { [P in K]: D } }[Digit];
type LargeIntersection = Field<"a"> & Field<"b"> & Field<"c"> & Field<"d"> & Field<"e">;

function action<T extends "save" | "load">(key: `on${Capitalize<T>}`) {
  const tooNarrow: "onSave" = key;
}

const later: number = "wrong";
type Repeated = Slot & Slot & Slot & Slot & Slot;

declare function property<T, A extends keyof T & string, B extends keyof T[A] & string>(
  object: T,
  key: `${A}.${B}`
): T[A][B];

const incorrect: number = property({ child: { name: "Ada" } }, "child.name");
