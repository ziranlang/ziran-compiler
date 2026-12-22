interface Row {
  id: string;
  next: Row | null;
}

function find(id: string): Row | undefined {
  return id ? { id, next: null } : undefined;
}

/* An assertion holds for a value that was just written, too. */
export function lengths(row: Row, rows: (Row | undefined)[]): number {
  let found: Row | undefined;
  found = find("a");
  const present: Row = found!;
  let nothing: Row | null = null;
  nothing = row.next;
  row.next = present.next;
  rows[0] = find("b");
  return (
    found!.id.length + nothing!.id.length + row.next!.id.length + rows[0]!.id.length
  );
}

/* An assertion is no guard: the next read is checked again. */
export function guarded(id: string): string {
  let found: Row | undefined;
  found = find(id);
  if (!found) {
    return "";
  }
  return found.id + found!.id;
}
