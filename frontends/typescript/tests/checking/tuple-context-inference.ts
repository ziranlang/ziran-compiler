type Box<T> = { value: T };
type Values<T extends Box<unknown>[]> = { [K in keyof T]: T[K]["value"] };

declare function unbox<T extends Box<unknown>[]>(
  items: [...T],
  callback: (...values: Values<T>) => void
): void;

declare const textBox: Box<string>, numberBox: Box<number>;
unbox([textBox, numberBox], (text, count) => {
  text.toUpperCase();
  count.toFixed();
});

declare function tuple<T extends unknown[]>(items: [...T]): T;

const pair: [number, string] = tuple([42, "name"]);
