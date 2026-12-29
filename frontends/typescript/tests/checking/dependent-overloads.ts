type Tag = "left" | "right";

function matchesTag(value: Tag, tag: "left"): value is "left";

function matchesTag(value: Tag, tag: "right"): value is "right";

function matchesTag(value: Tag, tag: Tag): boolean {
  return value === tag;
}

function addEntry<T extends Record<K, number>, K extends string>(
  sum: number,
  row: T,
  key: K
) {
  sum += row[key];
  return sum + row[key];
}

function* lengths(): IterableIterator<(text: string) => number> {
  yield* {
    *[Symbol.iterator]() {
      yield (text) => text.length;
    }
  };
}
