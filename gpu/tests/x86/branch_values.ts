function compare(a: any, b: any) {
  const equal = a === b;
  if (equal) {
    console.log("equal", equal);
  } else {
    console.log("different", equal);
  }
  const less = a < b;
  if (less) {
    console.log("less");
  } else {
    console.log("other", less);
  }
  if (a <= b) {
    console.log("at most");
  }
  if (a !== b) {
    console.log("distinct");
  }
}

for (const a of [NaN, -0, 1, 2, Infinity, "2", null, undefined]) {
  compare(a, 1);
  compare(a, a);
}
