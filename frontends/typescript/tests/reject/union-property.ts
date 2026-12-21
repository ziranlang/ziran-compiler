// TS2322
class C { constructor(readonly value: number | undefined = 1) {} }
const value: number = new C().value;
