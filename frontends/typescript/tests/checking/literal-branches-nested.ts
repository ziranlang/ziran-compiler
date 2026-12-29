const point = [{ at: { x: 1 } }, { at: { y: "hello" } }][0];
const x: number | undefined = point.at.x;
const y: string | undefined = point.at.y;
const tagged: { kind: "a"; x: number } | { kind: "b"; y: string } = {
  kind: "b",
  y: "ok"
};
