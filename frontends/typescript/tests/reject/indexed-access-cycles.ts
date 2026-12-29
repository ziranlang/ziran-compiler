type Loop = { value: Loop["value"] };

interface Box<T extends Box<T>> {
  item: T["item"];
}

interface Bad<T extends Bad<T>> {
  item: Bad<T>["item"];
}

class Direct {
  value: Direct["value"];
}
class Polymorphic {
  left: this["right"];
  right: this["left"];
}
type Choose<K extends "value" | "alt"> = { value: Choose<K>[K]; alt: number };
declare let loop: Choose<"value">;
const fail = loop.value;
declare let other: Choose<"alt">;
const ok: number = other.value;
const wrong: string = other.value;

function f<T extends { ok: string } | T["ok"]>() {}

type Missing<T> = T["absent"];
type Circular<T extends T["x"]> = T;
type Chain = { x: Chain["y"]; y: string };
const wrongAgain: Chain["x"] = 1;
class Valid {
  read: this["maybe"];
  maybe?: string;
}
type Pair = { left: Pair["right"]; right: Pair["left"] };
type Key = "value";
type ViaAlias = { value: ViaAlias[Key] };
type Unbounded<K extends string> = { value: Unbounded<K>[K] };
