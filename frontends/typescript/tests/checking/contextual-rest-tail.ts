declare const args: [number, boolean, ...string[]];
(function named(id, flag, ...labels) {
  const key: number = id;
  const active: boolean = flag;
  const names: string[] = labels;
})(...args);

declare function listen(cb: (...args: [number, string]) => void): void;

listen((...args) => {
  const pair: [number, string] = args;
});
listen((id, ...rest) => {
  const tail: [string] = rest;
});
listen((id, text, ...rest) => {
  const empty: [] = rest;
});

function forward<T extends any[]>(values: T) {
  (function (...args) {})(...values);
  function use(cb: (id: number, ...values: T) => void) {}
  use((...args) => {});
  use((id, ...args) => {});
}
