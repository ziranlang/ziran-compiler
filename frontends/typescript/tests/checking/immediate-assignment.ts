function calculate() {
  let count: number;
  const result = ((offset) => count + offset)((count = 2));
  return count + result;
}
