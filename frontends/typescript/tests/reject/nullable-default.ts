// TS2322
class C { constructor(readonly value = null) {} }
const value: number = new C().value;
