declare function config<T extends { kind: string }, const C extends { input: T }>(
  arg: { output: T } & C
): C;

const item = config({
  output: {} as { kind: "label" },
  input: { kind: "label" },
  count: 3
});
const three: 3 = item.count;
const label: "label" = item.input.kind;
