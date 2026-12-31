function invert(value: number) {
  console.log(!value, !!value, !(value + 0), !-value);
}

for (const value of [0, -0, 1, -1, 0.25, 1e-310, NaN, Infinity, -Infinity]) {
  invert(value);
}

function dynamic(value: any) {
  console.log(!value, !!value);
}

for (const value of [null, undefined, true, false, "", "test", {}, [], NaN]) {
  dynamic(value);
}
