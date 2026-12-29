declare function choose<T>(x: T): T;

declare function choose<T>(x: T, more: number): T[];

declare function choose<T, U>(x: T, y: U): [T, U];

type StringChoice = typeof choose<string>;
declare const pick: StringChoice;
const one: string = pick("x");
const many: string[] = pick("x", 2);
declare const maybe: (<T>(x: T) => T) | { label: string };
const selected = maybe<number>;
const make = Array<string>;
const items: string[] = new make("a", "b");
