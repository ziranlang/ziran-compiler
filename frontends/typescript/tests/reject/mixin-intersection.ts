// TS2345
type Base = new (id: number) => { id: number };
type Label = new (...args: any[]) => { label: string };
declare const Mixed: Label & Base;
new Mixed("wrong");
