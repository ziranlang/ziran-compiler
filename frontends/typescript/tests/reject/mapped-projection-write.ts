type Cells<T> = { [P in keyof T]: { value: T[P] } };

function write<T extends object>(cells: Cells<T>, out: T) {
  for (const k in cells) {
    out[k] = "wrong";
  }
}
