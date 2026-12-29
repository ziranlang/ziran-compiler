function update(value: number, step: number) {
  let total: number;
  total = value;
  total += step;
  total **= 2;
  return total;
}

function append(value: string | number) {
  if (typeof value === "string") {
    value += null;
    value += undefined;
    return value.toUpperCase();
  }
  value *= 3;
  return value;
}
