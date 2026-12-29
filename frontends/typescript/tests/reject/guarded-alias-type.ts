// TS2322
function narrow<T>(x: T) {
  if (typeof x === "string") {
    const n: number = x;
  }
}
