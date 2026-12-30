// An error that nothing catches, from a compiled function in another.
function inner(value: any): number { return value.missing.deeper; }
function outer(value: any): number {
  let total = 0;
  for (let i = 0; i < 3; i++) total += inner(i < 2 ? { missing: { deeper: i } } : {});
  return total;
}
console.log("before");
console.log(outer(1));
