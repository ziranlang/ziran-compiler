abstract class Model {
  id = 1;
}
declare const model: InstanceType<typeof Model>;
const id: number = model.id;
declare class Box {
  label: string;
}
type Both = InstanceType<typeof Model | typeof Box>;
const item: Both = new Box();

function mix<T extends abstract new (...args: any[]) => object>(Base: T) {
  abstract class Derived extends Base {}
  return Derived;
}

function concrete<T extends new (...args: any[]) => object>(Base: T) {
  class Derived extends Base {}
  return Derived;
}
