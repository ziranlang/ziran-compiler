function reverse<T extends unknown[], U extends unknown[]>(
  left: [...T],
  right: [...U]
): [...T, ...U] {
  return [...right, ...left];
}
