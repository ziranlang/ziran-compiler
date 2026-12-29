type Item<T extends readonly unknown[]> = T[0];
const nothing: Item<[]> = undefined;

function keys<T extends string[]>(
  a: keyof T,
  b: keyof [number, ...T],
  c: keyof (readonly [...T])
) {
  a = "slice";
  b = "map";
  b = "0";
  c = "slice";
}

type Methods<A> = { [P in keyof A & string as `read${Capitalize<P>}`]: () => A[P] };
declare const methods: Methods<string[]>;
const names: string[] = methods.readSlice()(0);
