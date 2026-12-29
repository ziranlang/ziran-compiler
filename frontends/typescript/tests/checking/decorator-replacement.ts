declare function wrap<T>(value: T, context: any): T;

declare function observe(value: any, context: any): void;

class Item {
  @wrap
  run() {}
  @observe
  get count() {
    return 1;
  }
  @observe
  id: string;
  constructor(id: string) {
    this.id = id;
  }
}
