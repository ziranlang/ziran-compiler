class EarlyRead {
  #value: number;
  constructor() {
    const first = this.#value;
    this.#value = 1;
    const next = this.#value;
  }
}
const keys = { proto: "prototype" } as const;
class Conflict {
  static [keys.proto]() {}
}
type Factory = new (...args: any[]) => {};

function extend<T extends Factory>(
  Base: T
): T & (new (...args: any[]) => { size: number }) {
  abstract class Extended extends Base {
    size = 1;
  }
  return Extended;
}
