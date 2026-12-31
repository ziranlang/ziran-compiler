function read(a: any, i: any) {
  return a[i];
}

function throughCopies(a: any, i: any) {
  const source = a;
  const index = i;
  const value = source[index];
  console.log(value, source === a, index === i);
}

function fixed(a: any) {
  console.log(a[0], a[1], a[2], a[10]);
}

const a: any[] = [23, 42, 99];
fixed(a);
for (const i of [
  0,
  -0,
  1,
  2,
  3,
  -1,
  -0.25,
  1.5,
  NaN,
  Infinity,
  4294967295,
  1e100,
  "1"
]) {
  console.log(read(a, i));
}
delete a[1];
fixed(a);
console.log(read(a, 1), read("abc", 1), read({ 1: "one" }, 1));
Object.defineProperty(a, "1", {
  get() {
    return 73;
  }
});
fixed(a);
console.log(read(a, 1), read(new Uint8Array([7, 8]), 1));

throughCopies(a, 1);
throughCopies(new Uint8Array([7, 8]), 1);
throughCopies({ 2: "two" }, 2);
throughCopies("abc", 1);
