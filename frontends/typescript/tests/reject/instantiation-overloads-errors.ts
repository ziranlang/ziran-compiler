declare function choose<T>(x: T): T;

type Excess = typeof choose<string, number>;
const invalid = choose<string, number>;
declare const mixed: (<T>(x: T) => T) | ((x: number) => number);
const partial = mixed<string>;
declare const dual: {
  <T extends string>(x: T): T;
  new <T extends number>(x: T): T;
};
type BadConstruct = typeof dual<string>;
type BadCall = typeof dual<number>;
const tooMany = Array<string, number>;
