// TS18048
function find(id: string): string | undefined {
  return id || undefined;
}
let found: string | undefined;
found = find("a");
const first: number = found!.length;
const second: number = found.length;
