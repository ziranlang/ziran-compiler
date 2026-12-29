declare function legacy(
  target: any,
  key: string,
  descriptor: PropertyDescriptor
): PropertyDescriptor;

declare function invalid(value: any, context: any): number;

declare function field(value: any, key: string): void;

class Item {
  @legacy
  run() {}
  @legacy
  get count() {
    return 1;
  }
  @invalid
  stop() {}
  @field
  id: string;
}
