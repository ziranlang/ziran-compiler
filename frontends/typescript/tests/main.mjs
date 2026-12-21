// JavaScript frontend package fixture: untyped objects, closures and destructuring.
import { print } from "ziran";

const make = (prefix) => (value) => `${prefix}-${value}`;
const label = make("js");
const { a, b = 7, ...rest } = { a: 2, c: 3, d: 4 };
const keys = Object.keys(rest).join(",");
let product = 1;
for (const n of [a, b, rest.c]) {
  product *= n;
}
print(label("frontend"), product, keys);
