function refine<T extends string | undefined>(raw: T, clean: NonNullable<T>) {
  raw = clean;
  clean = raw;
  const read: string = raw;
}

function field<T extends { value: number | null }>(
  raw: T["value"],
  clean: NonNullable<T["value"]>
) {
  raw = clean;
  clean = raw;
  const read: number = raw;
}

function partialValue<T>(
  value: Partial<T>[keyof T],
  present: NonNullable<Partial<T>[keyof T]>
) {
  value = present;
  present = value;
}

type Strings<T> = { [K in keyof T]: T[K] extends string ? K : never }[keyof T];
type Others<T> = { [K in keyof T]: T[K] extends string ? never : K }[keyof T];

function project<T>(
  all: keyof T,
  text: Strings<T>,
  other: Others<T>,
  a: Pick<T, Strings<T>>,
  b: Pick<T, Others<T>>
) {
  text = all;
  other = text;
  a = b;
  b = a;
}

type Choose<T> = T extends string ? true : false;

function redeclare<T, U>() {
  type Whole = T & U extends string ? true : false;
  type Each = Choose<T & U>;
  var result: Whole;
  var result: Each;
}

type CodeFor<T> = T extends string ? 1 : 2;

function writeCode<T extends string | number>(a: CodeFor<T>, b: CodeFor<T>) {
  a = b;
  a = 1;
  a = 2;
}

function writeItems<T>(items: T extends (infer E)[] ? E[] : never) {
  items = [1];
}
