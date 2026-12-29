interface Pipeline<Args extends unknown[], Output> {
  readonly run: (...args: Args) => Output;
  applyPrefix<P extends unknown[], S extends unknown[], R>(
    this: Pipeline<[...P, ...S], R>,
    ...args: P
  ): Pipeline<[...S], R>;
}

declare const pipeline: Pipeline<[string, number, boolean], Date>;
const tail = pipeline.applyPrefix("x", 1);
const completed: Date = tail.run(false);

declare function forward<A extends readonly unknown[]>(tag: string, ...args: A): A;

function invoke<U extends readonly unknown[]>(values: U) {
  return forward<U>("a", ...values);
}
