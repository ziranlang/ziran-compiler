// TS2345
type Alias = typeof Derived;
declare class Root<T> {}
declare class Base extends Root<Alias> {}

declare function mix<T extends new (...args: any[]) => any>(base: T): any;

declare class Derived extends mix(Base) {}
