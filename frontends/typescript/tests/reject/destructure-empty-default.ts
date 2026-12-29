// TS2322
declare const options: { count: number } | undefined;
const { count } = options ?? {};
const result: number = count;
