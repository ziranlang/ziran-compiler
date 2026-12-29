declare function finish<T extends unknown[]>(
  id: number,
  ...values: [...T, string]
): void;

finish(1);

declare function forward<A extends readonly unknown[]>(tag: string, ...args: A): A;

function invoke<U extends string[], V extends number[]>(values: U) {
  return forward<V>("a", ...values);
}

interface Stage<Args extends unknown[], Output> {
  readonly run: (...args: Args) => Output;
  take<P extends unknown[], S extends unknown[], R>(
    this: Stage<[...P, ...S], R>,
    ...args: P
  ): Stage<[...S], R>;
}

declare const stage: Stage<[number, boolean, string], number>;
const rest = stage.take(1);
rest.run("bad", "text");
rest.run(true);
stage.take("invalid");
