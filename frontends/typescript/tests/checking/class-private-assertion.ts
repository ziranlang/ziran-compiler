declare class Branded {
  #brand;
}
class Validator {
  #check(value: unknown): asserts value is string {
    if (typeof value !== "string") {
      throw new Error();
    }
  }
  read(value: unknown): string {
    this.#check(value);
    return value;
  }
}
