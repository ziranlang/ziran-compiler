type Args = Parameters<(this: Date, x: string, ...rest: number[]) => void>;
const args: Args = ["a", 1, 2];
type Init = ConstructorParameters<abstract new (...args: [string, number?]) => object>;
const init: Init = ["a"];
type Tail<T> = T extends (x: infer H, ...rest: infer R) => unknown ? R : never;
const rest: Tail<(x: string, y: number, ...z: boolean[]) => string> = [1, true, false];
type Suffix = Parameters<(...args: [...number[], string]) => void>;
const suffix: Suffix = [1, 2, "text"];
