declare function consume(...pairs: [string, number][]): void;

consume(
  ...new Map([
    ["a", 0],
    ["b", true]
  ])
);
consume(
  ...new Map([
    ["a", 0],
    [false, 1]
  ])
);
