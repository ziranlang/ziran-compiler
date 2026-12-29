declare function wrap<const T>(value: T): [T, typeof value];

const result = wrap("key");
const wrong: number = result[1];
