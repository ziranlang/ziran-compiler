declare class Base {
  constructor(id: number);
  constructor(id: string);
  id: number;
  static title: string;
}
declare class Label {
  constructor(...args: any[]);
  label: string;
  static tag: number;
}
declare const Left: typeof Base & typeof Label;
declare const Right: typeof Label & typeof Base;
const id: number = new Right(1).id;
const label: string = new Left("2").label;
const title: string = Right.title;
const tag: number = Left.tag;
