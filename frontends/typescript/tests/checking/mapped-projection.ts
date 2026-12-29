type Cell<T> = { value: T };
type Cells<T> = { [P in keyof T]: Cell<T[P]> };

declare function read<T>(cell: Cell<T>): T;

function collect<T extends object>(cells: Cells<T>): T {
  const out = {} as T;
  for (const k in cells) {
    out[k] = read(cells[k]);
  }
  return out;
}

declare function assign<T>(cells: Cells<T>, values: T): void;

const cells = { x: { value: 1 }, y: { value: "ok" } };
assign(cells, { x: 2 });

declare function entries<T, K extends string>(obj: { [P in K]: T }): { [P in K]: T };

const entry: string | number = entries({ x: 1, y: "text" }).x;
type Indirect<T, U extends keyof T, K extends U> = Pick<T, K>;
type Joined<T, U, K extends keyof T | keyof U> = Pick<T & U, K>;

declare function selectKeys<T, K extends keyof T>(obj: T, keys: K[]): Pick<T, K>;

declare const dynamic: any;
const selected: { x: any; y: any } = selectKeys(dynamic, ["x", "y"]);
