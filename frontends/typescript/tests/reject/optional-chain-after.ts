// TS18048
export function read(items: string[] | undefined) {
  items?.at(items.length - 1);
  return items.length;
}
