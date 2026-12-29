declare function wrap<const T>(value: T): [T, typeof value];

const result = wrap("key");
const exact: "key" = result[1];
