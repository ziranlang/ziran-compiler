// TS18048
export function read(items: string[] | undefined) {
  let last: string[] | undefined = items;
  last?.at(((last = undefined), 0));
  return last.length;
}
