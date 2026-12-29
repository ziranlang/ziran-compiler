type NumericPart<S> = S extends `${infer N extends number}` ? N : never;
type Positions<T> = NumericPart<Extract<keyof T, string>>;

declare function read<I extends Positions<[number, string]>>(index: I): void;

read(2);
read("0");
const bad: NumericPart<"invalid"> = 0;
const offByOne: NumericPart<"12"> = 13;
type Capture<T> = T extends `id:${infer N extends number}!` ? N : never;
const wrongSign: Capture<"id:-23!"> = 23;
const wrongPrefix: Capture<"other:1!"> = 1;
type Wrap<S> = Lowercase<`F${S & string}` & `${S & string}F`>;
const upper: Wrap<""> = "F";
const expanded: `${1.1}` = "1.1000000000000001";
