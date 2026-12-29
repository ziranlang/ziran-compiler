class Empty implements PromiseLike<string> {}

interface Broken {
  then(accept: (value: number) => unknown): void;
}

declare const broken: Broken;
const bad: PromiseLike<number> = broken;
declare const like: PromiseLike<number>;
const full: Promise<number> = like;
const chained: Promise<number> = like.then((value) => value);
like.catch(() => 0);
like.finally(() => {});

declare function unwrap<T>(source: PromiseLike<T>): T;

const wrong: string = unwrap(Promise.resolve(1));

interface Restricted<T> {
  value: T;
  then<U = number, V = never>(
    this: Restricted<never>,
    accept?: ((x: number) => U | PromiseLike<U>) | null,
    reject?: ((err: any) => V | PromiseLike<V>) | null
  ): PromiseLike<U | V>;
}

declare const guarded: Restricted<string>;
const structural: PromiseLike<number> = guarded;
const mismatch: PromiseLike<string> = guarded;
guarded.then((n) => n);

async function read() {
  await guarded;
}

interface Fixed {
  then(accept: (value: number) => unknown): PromiseLike<number>;
}

declare const fixed: Fixed;
const cannotMap: PromiseLike<number> = fixed;
