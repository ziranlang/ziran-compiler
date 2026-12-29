const literal = 1;
const a = literal as const;
const b = (true ? 1 : 2) as const;
const c = <const>Math.random();
const d: { value: 1 } = { value: 2 } as const;
