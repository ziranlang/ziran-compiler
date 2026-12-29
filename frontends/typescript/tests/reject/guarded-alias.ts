// TS2339
function inspect(x: { kind: "a"; value: string } | { kind: "b" }) {
  const tag = x.kind;
  x = { kind: "b" };
  if (tag === "a") {
    return x.value;
  }
}
