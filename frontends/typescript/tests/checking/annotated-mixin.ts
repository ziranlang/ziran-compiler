type Ctor<T> = new (...args: any[]) => T;

function add<T extends Ctor<{}>>(Base: T): Ctor<{ tag: string }> & T {
  return class extends Base {
    tag = "ok";
  };
}

class Original {
  id = 1;
}
const Mixed = add(Original);
const id: number = new Mixed().id;
const tag: string = new Mixed().tag;
