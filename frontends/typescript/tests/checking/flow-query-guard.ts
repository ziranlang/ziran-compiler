function check<T extends string>(value: T): never {
  if (typeof value === "string") {
    throw new Error();
  }
  return value;
}

function narrowed(obj: { key: "left" | "right" }) {
  if (obj.key === "left") {
    const left: "left" = null as unknown as typeof obj.key;
  }
}
