type Cell<T> = { value: T };
type Cells<T> = { [P in keyof T]: Cell<T[P]> };

declare function unwrap<T>(cells: Cells<T>): T;

declare const pair: [Cell<number>, Cell<string>, ...Cell<boolean>[]];
const parts = unwrap(pair);
const first: number = parts[0];
const second: string = parts[1];
declare const many: Cell<number>[];
const values: number[] = unwrap(many);
const record = unwrap({ label: { value: "hi" } });
const label: string = record.label;
type Deep<T> = { readonly [P in keyof T]: Deep<T[P]> };
const leaf: Deep<{ nested: { n: number } }> = { nested: { n: 1 } };
const either: Cells<string | { id: number }> = "ok";

function same<T, K extends keyof T, U>() {
  var a: Partial<T>;
  var a: { [P in keyof T]?: T[P] };
  var b: Readonly<T>;
  var b: { readonly [P in keyof T]: T[P] };
  var c: Pick<T, K>;
  var c: { [P in K]: T[P] };
  var d: Record<K, U>;
  var d: { [P in K]: U };
}
