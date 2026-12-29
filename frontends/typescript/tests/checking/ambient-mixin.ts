declare class Parent {
  label: string;
}

declare function mix<T extends new () => object>(base: T): T;

declare class Child extends mix(Parent) {}
const label: string = new Child().label;

declare class Root<T> {}
declare class Explicit extends Root<typeof Derived> {
  constructor();
}
declare class Derived extends mix(Explicit) {}
declare class InstanceBase extends Root<Other> {}
declare class Other extends mix(InstanceBase) {}
