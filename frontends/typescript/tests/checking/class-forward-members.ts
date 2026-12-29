const token = Symbol();
class Outer {
  read = () => this.prefix + this.suffix;
  prefix = "";
  Inner = class extends Outer {
    copy = this.suffix;
  };
  [token]: number;
  constructor(public suffix: string) {
    this[token] = 1;
  }
}
const message: string = new Outer("ok").read();
type Factory = new (...args: any[]) => { size: number };

function extend<T extends Factory>(Base: T): T & Factory {
  abstract class Extended extends Base {}
  return Extended;
}
