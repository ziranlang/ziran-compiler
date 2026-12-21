// TS2322
class C { constructor(public value = 1) {} }
new C().value = "bad";
