interface Selector<T> {
  (): T;
  (id: number): T;
}

declare const get: Selector<"a"> | Selector<"b">;
const selected: "a" | "b" = get(123);
