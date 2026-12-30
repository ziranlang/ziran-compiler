// Every operation that machine code does itself for numbers, on other values too.
const values: any[] = [0, -0, 1, -1, 2.5, NaN, Infinity, 4294967295, 1e300, "", "a", "10", true, false,
  null, undefined, [], [3], {}, 12345678901234567890n];

function attempt(name: string, run: () => any): string {
  try {
    const result = run();
    return name + "=" + (typeof result === "bigint" ? result.toString() + "n" : Object.is(result, -0) ? "-0" : String(result));
  } catch (error: any) {
    return name + "!" + error.name;
  }
}

function operate(a: any, b: any): string[] {
  return [
    attempt("+", () => a + b), attempt("-", () => a - b), attempt("*", () => a * b), attempt("/", () => a / b),
    attempt("%", () => a % b), attempt("<", () => a < b), attempt("<=", () => a <= b), attempt(">", () => a > b),
    attempt(">=", () => a >= b), attempt("==", () => a == b), attempt("!=", () => a != b),
    attempt("===", () => a === b), attempt("!==", () => a !== b), attempt("|", () => a | b),
    attempt("<<", () => a << b), attempt(">>>", () => a >>> b), attempt("&&", () => a && b), attempt("||", () => a || b),
  ];
}

function branch(a: any, b: any): number {
  let taken = 0;
  if (a < b) taken += 1;
  if (a <= b) taken += 2;
  if (a > b) taken += 4;
  if (a >= b) taken += 8;
  if (a === b) taken += 16;
  if (a !== b) taken += 32;
  if (a == b) taken += 64;
  if (a) taken += 128;
  if (!b) taken += 256;
  if (!(a < b) && !(a >= b)) taken += 512;
  while (a < b) { taken += 1024; break; }
  do { taken += 2048; } while (taken < 4096 && a);
  return taken;
}

let line = "";
for (let i = 0; i < values.length; i++) {
  for (let j = 0; j < values.length; j++) {
    line = operate(values[i], values[j]).join(" ");
    if ((i * 7 + j) % 5 === 0) console.log(i, j, line);
    let sum = 0;
    for (let k = 0; k < line.length; k++) sum = (sum * 31 + line.charCodeAt(k)) | 0;
    let taken = "threw";
    try { taken = String(branch(values[i], values[j])); } catch (error: any) { taken = error.name; }
    console.log(sum, taken);
  }
  const one = values[i];
  console.log(attempt("neg", () => -one), attempt("plus", () => +one), attempt("not", () => !one), attempt("~", () => ~one), typeof one);
}
