function check<T extends string | number>(value: T): never {
  if (typeof value === "string") {
    throw new Error();
  }
  return value;
}

function changed(obj: { key: "left" | "right" }) {
  if (obj.key === "left") {
    obj.key = "right";
    const left: "left" = null as unknown as typeof obj.key;
  }
}
