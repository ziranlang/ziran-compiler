// TS2345
declare function mix(base: new () => object): new () => object;

declare class Child extends mix(42) {}
