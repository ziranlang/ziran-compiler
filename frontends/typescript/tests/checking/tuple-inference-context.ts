declare const pair: [number, label: string];
const copy: [number, string] = ((...args) => args)(...pair);
const tail: [string, boolean] = ((first, ...rest) => rest)(...pair, true);
const direct: [number, string] = ((...args) => args)(1, "ok");
const empty: [] = ((...args) => args)();

declare function keep<T extends [any, any]>(value: T): T;

let mutable = keep([1, "one"]);
mutable = [2, "two"];
declare const decorate: any;
class Row {
  @decorate
  data: readonly [string, number] = ["foo", 42];
}
