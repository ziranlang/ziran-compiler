function forward<T extends any[]>(values: T) {
  function use(cb: (id: number, ...values: T) => void) {}
  use((id, extra, ...tail) => {});
}

declare function listen(cb: (...args: [number, string]) => void): void;

listen((id, ...rest) => {
  const invalid: boolean = rest[0];
});
declare const args: [number, boolean, ...string[]];
(function named(id, flag, ...labels) {
  const invalid: number = labels[0];
})(...args);
