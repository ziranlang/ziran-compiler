declare namespace Models {
  class Base {
    run(): void;
  }
  class Child extends Base {
    override run(): void;
    override absent(): void;
  }
}
class ParentClass {
  static known = 1;
}
class DerivedClass extends ParentClass {
  static override known = 2;
  static override missing = 3;
}
