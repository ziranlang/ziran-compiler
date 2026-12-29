type Frame<T extends unknown[]> = [string, ...T, number];
type Packet = Frame<[boolean] | [string, string]>;
const wrong: Packet = ["id", "a", 1];
const impossible: Frame<never> = ["id", 1];
