type LabelFor<T> = T extends string ? "text" : T extends number ? "count" : false;

function label<T extends number | string>(name: LabelFor<T>) {
  const text: "text" | "count" = name;
  return text;
}

function firstItem<T>(items: T extends (infer E)[] ? E[] : never) {
  const first: unknown = items[0];
  return first;
}

function alreadyPresent<T extends string | number>(value: T) {
  const present: NonNullable<T> = value;
  return present;
}

type TextKeys<T> = { [K in keyof T]: T[K] extends string ? K : never }[keyof T];

function fields<T>(base: T, key: TextKeys<T>) {
  const anyKey: keyof T = key;
  const subset: Pick<T, TextKeys<T>> = base;
  const same: Pick<T, TextKeys<T>> = subset;
  return same;
}

type KeyDifference<K extends keyof any, U extends keyof any> = ({ [P in K]: P } & {
  [P in U]: never;
} & { [key: string]: never })[K];

interface Row {
  id: string;
  extra: KeyDifference<keyof this, "id">;
}

function guarded<T>(raw: T, result: NonNullable<T>) {
  if (raw != null) {
    result = raw;
  }
  return result;
}
