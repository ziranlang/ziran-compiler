// TS18047
function report(): void {}

export function read(value: { count: number } | null): number {
  if (!value) {
    report();
  }
  return value.count;
}
