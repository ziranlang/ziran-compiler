class Hidden {
  private x?: number;
}
declare const hidden: Hidden;
const visible = { x: 1, y: 2 };
const merged = { ...visible, ...hidden };
merged.y;
merged.x;
declare const part: { a: number } | undefined;
var combined: {} | { a: number };
var combined = { ...part };
