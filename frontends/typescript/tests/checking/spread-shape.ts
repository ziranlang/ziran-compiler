class Point {
  x = 1;
}
const point = new Point();
const offset = {
  ...point,
  next(): number {
    return this.x + 1;
  }
};

function join<T, U>(pair: T | U, tagged: T | { tag: string }) {
  return { ...pair, ...tagged, id: 1 };
}

declare const part: { a: number } | undefined;
var combined: { a?: number };
var combined = { ...part };
