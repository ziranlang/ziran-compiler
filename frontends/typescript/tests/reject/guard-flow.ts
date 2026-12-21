// TS18046
function object(value: unknown): value is Record<string, unknown> {
  return !!value && typeof value === "object";
}

export function read(value: unknown): number {
  if (object(value)) {
    return value.count;
  }
  return value.count;
}
