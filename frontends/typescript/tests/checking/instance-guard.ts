interface Box<T> {
  value: T;
}

declare const BoxCtor: { new <T>(): Box<T> };

function unpack(input: Box<number> | string) {
  if (input instanceof BoxCtor) {
    const count: number = input.value;
    return count;
  }
  return input.length;
}

interface Label {
  label: string;
}

declare const Tagged: {
  prototype: Box<number>;
  new (): Box<string>;
  [Symbol.hasInstance](item: unknown): item is Label;
};

function readLabel(item: unknown) {
  if (item instanceof Tagged) {
    return item.label;
  }
}

function testPattern(pattern: { title: string }) {
  if (pattern instanceof RegExp) {
    return pattern.test(pattern.title);
  }
}
