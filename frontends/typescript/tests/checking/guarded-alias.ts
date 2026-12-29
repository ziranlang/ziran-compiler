type Choice = { kind: "a"; data: number } | { kind: "b"; data: string };

function inspect(this: { choice: Choice }) {
  const tag = this.choice.kind;
  if (tag === "a") {
    const n: number = this.choice.data;
  }
  const { kind: key, data } = this.choice;
  if ("b" === key) {
    const s: string = data;
    const original: string = this.choice.data;
  }
}

class Example {
  id = 1;
}

function narrow<T>(value: T) {
  if (value instanceof Example) {
    const a: T = value;
    const b: Example = value;
  }
  if (typeof value === "string") {
    const a: T = value;
    const b: string = value;
  }
}

async function settle<T extends readonly unknown[]>(items: T) {
  return Promise.allSettled(items);
}

function choose(x: 1 | 2 | undefined): number {
  switch (x ?? 1) {
    case 1:
      return 1;
    case 2:
      return 2;
  }
}
