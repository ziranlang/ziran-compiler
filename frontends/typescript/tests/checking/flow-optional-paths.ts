type Cell = { value: string | number; get(): number; error: object };

function paths(cell: Cell | undefined, n: number, nullable: number | null) {
  if (cell?.get() === n) {
    cell.value;
  }
  if (cell?.value == n) {
    cell.value;
  }
  if (cell?.value === nullable) {
    cell.value;
  }
  if (typeof cell?.value === "number") {
    cell.value;
  }
  if (cell?.error instanceof Error) {
    cell.value;
  }
}

function calls(test: ((x: unknown) => x is string) | undefined, x: unknown) {
  if (test?.(x)) {
    test(x);
    x.toUpperCase();
  }
}

function cursor(list: { tag: "a" | "b" }[], i: number) {
  if (list[i]?.tag === "a") {
    i += 1;
    if (list[i]?.tag === "b") {
      return;
    }
  }
}

function each(o: { a?: { b: Record<string, number> } }) {
  for (const key in o.a?.b) {
    o.a.b[key].toFixed();
  }
}
