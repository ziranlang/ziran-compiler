declare const syncSource: Generator<number, void, string>;
declare const asyncSource: AsyncGenerator<number, void, string>;

async function read() {
  for await (const n of syncSource) {
    n.toFixed();
  }
  for await (const n of asyncSource) {
    n.toFixed();
  }
}

function* wrong(): Generator<number, void, boolean> {
  yield* syncSource;
}

async function* wrongAsync(): AsyncGenerator<number, void, boolean> {
  yield* syncSource;
  yield* asyncSource;
  yield* [Promise.resolve("bad")];
}

function* implicit() {
  const text = yield 1;
}

declare function use<T>(make: () => Generator<number, void, T>): void;

use<string>(function* () {
  const text = yield 1;
  text.toFixed();
});

async function* invalidItem(): AsyncIterable<number> {
  yield Promise.resolve("wrong");
}
