class Container<T> {
  constructor(readonly task: PromiseLike<T>) {}
}

function wrap<T>(input: T): Container<T> {
  return new Container(Promise.resolve(input));
}

declare class Deferred<T> implements PromiseLike<T> {
  then<U = T, V = never>(
    this: Deferred<T>,
    accept?: ((value: T) => U | PromiseLike<U>) | null,
    reject?: ((reason: any) => V | PromiseLike<V>) | null
  ): PromiseLike<U | V>;
}
declare const pending: Deferred<number>;
const like: PromiseLike<number> = pending;
const nextValue: PromiseLike<string> = like.then((value) => value.toFixed());
