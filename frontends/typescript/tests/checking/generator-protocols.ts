declare const syncSource: Generator<number, void, boolean>;
declare const asyncSource: AsyncGenerator<number, void, boolean>;
declare const free: AsyncGenerator<number, void, undefined>;

async function read() {
  for await (const n of free) {
    n.toFixed();
  }
}

async function* forward(): AsyncGenerator<number, void, boolean> {
  yield* syncSource;
  yield* asyncSource;
  yield* [Promise.resolve(1), 2];
}

async function* items(): AsyncIterable<number> {
  yield Promise.resolve(1);
}

async function* partial(): { next(...args: [] | [number | PromiseLike<number>]): any } {
  const value = yield;
}

declare function use<T>(
  make: () => Generator<number, void, T> | AsyncGenerator<number, void, T>
): void;

use<string>(function* () {
  const text = yield 1;
  text.toUpperCase();
});
use<string>(async function* () {
  const text = yield 1;
  text.toUpperCase();
});

function* unionResult():
  Generator<number, void, string> | AsyncGenerator<number, void, string> {
  yield 1;
}
