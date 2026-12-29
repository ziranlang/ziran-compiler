import { print } from "ziran";

const ctor = Object;
const descriptor = Object.getOwnPropertyDescriptor;
const own = ctor.hasOwn;
const from = ctor.fromEntries;
const same = Object.is;

export function main() {
  const record = from([["answer", 43]]);
  const field = descriptor(record, "answer");
  const parent = {};
  const child = Object.create(parent);
  const bare = Object.create(null);
  if (
    !(parent instanceof Object) ||
    !(child instanceof ctor) ||
    !([] instanceof Object) ||
    bare instanceof Object ||
    bare instanceof ctor
  ) {
    throw new Error("Object prototype chain");
  }
  const present: boolean = own(record, "answer");
  if (
    !field ||
    field.value !== 43 ||
    !present ||
    own(record, "toString") ||
    !same(ctor.getOwnPropertyDescriptor, descriptor) ||
    same(0, -0)
  ) {
    throw new Error("Object static aliases");
  }
  print("object-alias", field.value);
}
