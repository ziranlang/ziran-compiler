// TS2540
class C { constructor(readonly value = 1) {} }
new C().value = 2;
