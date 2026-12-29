type Args = ["a", number] | ["b", string];
const receive: (...args: Args) => void = (kind: "a" | "b", data: number) => {};
