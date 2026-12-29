function copyList<T extends readonly string[], S extends T>(
  list: T,
  copy: [...S],
  view: readonly [...T]
) {
  list = copy;
  view = list;
  view = copy;
}

function repeatPair<T extends [number, string]>(source: [...T, ...T]) {
  const pairs: [number, string, number, string] = source;
}
