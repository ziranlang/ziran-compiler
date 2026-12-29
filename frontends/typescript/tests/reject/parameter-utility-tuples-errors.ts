type Bad = Parameters<number>;
type Invalid = ConstructorParameters<() => void>;
type Args = Parameters<(value: string, ...rest: number[]) => void>;
const missing: Args = [];
const wrong: Args = [42];
type Init = ConstructorParameters<new (n: number) => object>;
const invalid: Init = ["bad"];
