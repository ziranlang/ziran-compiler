// TS2741
function missing<T>(value: Partial<T>) {
  const x: { name: string } = value;
}
