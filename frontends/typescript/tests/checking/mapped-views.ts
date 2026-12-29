type Clean<T> = { [K in keyof T]-?: NonNullable<T[K]> };
type Writable<T> = { -readonly [K in keyof T]: T[K] };

function views<T>(full: Clean<T>, mutable: Writable<T>, source: T) {
  const required: Required<T> = full;
  mutable = source;
  source = mutable;
  const optional: Partial<T> = full;
}

type Strings<T extends unknown[]> = { [K in keyof T]: string };
declare const projected: Strings<any>;
const labels: string[] = projected;

function patch<T, K extends keyof T>(target: T, delta: Pick<T, K>) {
  for (const key in delta) {
    target[key] = delta[key];
  }
}

patch({ x: 1, y: 2 }, { y: 3 });

function read<K extends string>(table: Record<K, string>, key: K): string {
  return table[key];
}
