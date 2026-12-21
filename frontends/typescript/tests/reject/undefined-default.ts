// TS2322
class C { constructor(readonly value = undefined) {} }
const value: number = new C().value;
