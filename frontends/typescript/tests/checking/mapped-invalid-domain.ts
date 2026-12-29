type Labels = { a: "id"; b: "id" };
type Valid<K extends keyof Labels> = { [P in Labels[K]]: true };
type Open = { [P in any]: number };
const valid: Open["sample"] = 1;
