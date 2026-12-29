class Base {
  isChild(): this is Child {
    return this instanceof Child;
  }
  later(): this {
    return this;
  }
}
class Child extends Base {
  child() {}
}
const base: Base = new Child();
new Child().later().child();
if (base.isChild()) {
  base.child();
}
const test: (value: unknown) => value is Base = (value: unknown): value is Child =>
  value instanceof Child;
