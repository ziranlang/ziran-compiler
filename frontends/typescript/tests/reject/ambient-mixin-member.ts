// TS2322
declare class Parent {
  label: string;
}

declare function mix<T extends new () => object>(base: T): T;

declare class Child extends mix(Parent) {}
const label: number = new Child().label;
