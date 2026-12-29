declare const pair: [number, label: string];
const copy = ((...args) => args)(...pair);
const wrong: boolean = copy[1];

declare function keep<T extends [any]>(value: T): T;

let missing = keep([undefined]);
missing = ["wrong"];
let count = keep([1]);
count = [false];
declare const decorate: any;
class Row {
  @decorate
  data: readonly [string, number] = ["foo", false];
}
