function calculate() {
  let count: number;
  let missing: number;
  return ((first, second) => count + missing + second)(count, (count = 2));
}
