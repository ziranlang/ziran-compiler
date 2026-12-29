const enum Code {
  Ok = 1,
  Missing = 2
}
const direct = Code.Ok;
const byName = Code["Missing"];
const asObject = Code;
const reverse = Code[Code.Ok];
