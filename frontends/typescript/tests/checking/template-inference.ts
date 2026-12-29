type NumericPart<S> = S extends `${infer N extends number}` ? N : never;
type Positions<T> = NumericPart<Extract<keyof T, string>>;

interface Slots<T extends readonly unknown[]> {
  read<I extends Positions<T>>(index: I): T[I];
}

declare const slots: Slots<readonly [string, number]>;
const first: string = slots.read(0);
const second: number = slots.read(1);
const decimal: NumericPart<"1.1"> = 1.1;
const padded: NumericPart<"01"> = 3;
const radix: NumericPart<"0x10"> = 31;
type Wrap<S> = Lowercase<`F${S & string}` & `${S & string}F`>;
type Match<S> = Wrap<S> extends "f" ? true : false;
const matched: Match<""> = true;
const nested: Uppercase<`prefix-${`a${"b"}`}`> = "PREFIX-AB";
const printed: `${NumericPart<"1.1">}` = "1.1";
