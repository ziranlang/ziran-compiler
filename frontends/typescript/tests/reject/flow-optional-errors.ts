function paths(cell: { value: number } | undefined, nullable: number | null) {
  if (cell?.value == nullable) {
    cell.value;
  }
  if (cell?.value !== null) {
    cell.value;
  }
  if (cell?.value === undefined) {
    cell.value;
  }
  switch (cell?.value) {
    case undefined:
      cell.value;
      break;
    case 3:
      cell.value;
      break;
    default:
      cell.value;
  }
}

function nested(o: { a?: { b?: { c: number } } }) {
  o.a.b.c;
  if (o.a?.b?.c === 42) {
    o.a.b.c;
  }
}

function asserted() {
  let a: string;
  a!.toUpperCase();
  a.toUpperCase();
  let b: string | undefined;
  b = undefined;
  b!.toUpperCase();
  b!.toFixed();
  b.toUpperCase();
}
