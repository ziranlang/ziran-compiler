// TS2322
function maybe(): number | undefined { return undefined; }
class C { constructor(readonly value = maybe()) {} }
const value: number = new C().value;
