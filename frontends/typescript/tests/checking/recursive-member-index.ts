interface NodeLike<T extends NodeLike<T>> {
  data: T["data"];
}

type PickSlot<K extends "current" | "next"> = { current: PickSlot<K>[K]; next: string };
declare const item: PickSlot<"next">;
const text: string = item.current;
type Forward = { a: Forward["b"]; b: number };
const pair: Forward = { a: 1, b: 2 };
