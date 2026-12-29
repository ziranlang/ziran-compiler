class Values extends Iterator<string> {
  next() {
    return { done: false as const, value: "value" };
  }
}
declare const object: IteratorObject<string>;
declare const generator: Generator<string>;

function resources() {
  using a = new Values();
  using b = object;
  using c = generator;
  using d = [1].values();
}

declare const asyncObject: AsyncIteratorObject<string>;

async function asyncResources() {
  await using a = asyncObject;
  await using b = new Values();
}

function* generate() {
  yield 1;
}

function consume() {
  using generated = generate();
}
