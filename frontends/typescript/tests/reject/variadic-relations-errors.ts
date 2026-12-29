function compareLists<T extends readonly string[], S extends T>(
  source: T,
  copy: [...T],
  narrow: [...S],
  view: readonly [...T]
) {
  narrow = copy;
  copy = source;
  copy = view;
}

function compareTagged<T extends string[], S extends T>(
  source: [number, ...T],
  narrow: [number, ...S]
) {
  narrow = source;
}

function repeatPair<T extends [number, string]>(source: [...T, ...T]) {
  const pairs: [number, string, string, number] = source;
}
