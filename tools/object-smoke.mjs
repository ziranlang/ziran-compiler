import { print } from "ziran";

const from = Object.fromEntries;
const own = Object.hasOwn;
const key = Symbol("entry");
let order = "";
const entry = {
  get 0() {
    order += "k";
    return {
      [Symbol.toPrimitive](hint) {
        order += hint;
        return key;
      }
    };
  },
  get 1() {
    order += "v";
    return 43;
  }
};
const result = from([entry, ["__proto__", 7]]);
const proxy = new Proxy(result, {
  getOwnPropertyDescriptor(target, name) {
    order += "d";
    return Reflect.getOwnPropertyDescriptor(target, name);
  },
  get() {
    throw Error("unexpected property read");
  }
});
if (
  !own(proxy, key) ||
  order !== "kvstringd" ||
  result.__proto__ !== 7 ||
  own(own, "prototype") ||
  !Object.is(NaN, NaN) ||
  Object.is(0, -0) ||
  !Object.is(1n, 1n) ||
  own(result, "toString")
) {
  throw Error("Object adapter boundary");
}
let closed = 0;
const iterator = {
  [Symbol.iterator]() {
    return this;
  },
  next() {
    return { value: 1, done: closed !== 0 };
  },
  return() {
    closed++;
    throw Error("secondary");
  }
};
try {
  from(iterator);
  throw Error("accepted primitive entry");
} catch (error) {
  if (error.name !== "TypeError" || closed !== 1) {
    throw error;
  }
}
Object.hasOwn = () => false;
if (Object.hasOwn(result, key) || !own(result, key)) {
  throw Error("live member");
}
print("object-adapter", result[key]);
