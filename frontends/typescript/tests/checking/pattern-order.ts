let index: 0 | 1 = 0;
let item: 0 | 1 | 9;
[{ [(index = 1)]: item } = [9, index] as const] = [];
const beforeWrite: 0 = item;
const afterWrite: 1 = index;

interface Component {
  data: any;
  init(data?: any): void;
}

declare function register<T extends object>(
  obj: T & Partial<Component> & ThisType<T & Component>
): T;

register({
  schema: { num: 0 },
  init() {
    this.data.num = 0;
  }
});
