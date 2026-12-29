class BaseField {
  count = 1;
}
class ChildField extends BaseField {
  declare count;
  declare missing;
}
const wrong: string = new ChildField().count;
class DuplicateField {
  private value: number;
  get value() {
    return 1;
  }
  set value(input) {}
}
class Guards {
  #check = (v: unknown): asserts v is string => {};
  #guard(v: unknown): asserts v is string {}
  test(v: unknown) {
    this.#check(v);
    new Guards().#guard(v);
  }
}
