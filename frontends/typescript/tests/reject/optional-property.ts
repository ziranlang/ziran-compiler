// TS2322
class C { constructor(readonly value?: number) {} }
const value: number = new C().value;
