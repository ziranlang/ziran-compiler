// TS2345
class C { constructor(readonly value = 1) {} }
new C("bad");
