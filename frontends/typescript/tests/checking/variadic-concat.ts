function join<T extends unknown[], U extends unknown[]>(
  left: [...T],
  right: [...U]
): [...T, ...U] {
  return [...left, ...right];
}

const joined: [string, number, boolean] = join(["s", 1], [true]);
