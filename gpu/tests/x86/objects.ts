// Fields, elements, closures, classes and exceptions, with garbage in between.
class Point {
  static made = 0;
  constructor(public x: number, public y: number) { Point.made++; }
  get length(): number { return Math.sqrt(this.x * this.x + this.y * this.y); }
  add(other: Point): Point { return new Point(this.x + other.x, this.y + other.y); }
}
class Named extends Point {
  constructor(x: number, y: number, public name: string) { super(x, y); }
  add(other: Point): Point { const sum = super.add(other); return new Named(sum.x, sum.y, this.name + "+"); }
}

function counter(start: number) {
  let count = start;
  return { up: () => ++count, down: () => --count, read: () => count };
}

// The same place in the code reads records of different shapes.
function read(record: any): any { return record.x; }
function write(record: any, value: any): void { record.x = value; }
const frozen = Object.freeze({ x: 5 });
const shapes: any[] = [{ x: 1 }, { y: 2, x: 3 }, new Point(4, 5), frozen, { get x() { return 6; }, set x(v) { console.log("set", v); } },
  Object.create({ x: 7 }), { y: 1 }, "text", [1, 2], new Proxy({ x: 8 }, { get: (t, k) => String(k) })];
for (let round = 0; round < 3; round++) {
  for (const shape of shapes) {
    try { write(shape, round * 10); } catch (error: any) { console.log(error.name); }
    console.log(String(read(shape)));
  }
}
try { read(null); } catch (error: any) { console.log(error.name); }

// Elements of arrays with and without holes, numeric arrays, strings and wrong keys.
function sum(list: any, from: number, to: number): any {
  let total: any = 0;
  for (let i = from; i < to; i++) total += list[i];
  return total;
}
const sparse: any[] = [1, 2, 3];
sparse[6] = 9;
for (const list of [[1, 2, 3], sparse, new Uint8Array([250, 251, 252]), new Float64Array([0.5, 1.5]), new Int16Array([-3, 4]), "abc", { 0: 1, 1: 2 }] as any[]) {
  console.log(String(sum(list, 0, 3)), String(sum(list, -1, 1)), String(list[0.5]), String(list["1"]), String(list.length));
}
for (const made of [new Uint8Array(4), new Int8Array(4), new Uint8ClampedArray(4), new Uint16Array(4), new Int32Array(4), new Uint32Array(4), new Float32Array(4), new Float64Array(4)] as any[]) {
  const given = [1.7, -1, 300, 4294967297, NaN, 1e30, "12", true];
  for (let i = 0; i < given.length; i++) { made[i & 3] = given[i]; console.log(made.constructor.name, made[i & 3], made[4]); }
}

// Records, strings, closures and boxes that only registers hold while others are made.
let kept: any = null, total = 0;
function churn(depth: number, label: string): any {
  const mine = { label, inner: null as any, list: [depth, label + depth] };
  if (depth > 0) mine.inner = churn(depth - 1, label + String(depth % 10));
  const make = counter(depth);
  make.up(); make.up(); make.down();
  total += make.read() + mine.label.length + mine.list.length + (mine.inner ? mine.inner.list[1].length : 0);
  return mine;
}
for (let i = 0; i < 400; i++) { const made = churn(20, "k" + i); if (i % 100 === 0) kept = made; }
console.log(total, kept.label, kept.inner.inner.list[1]);
let point = new Point(0, 0);
for (let i = 0; i < 20000; i++) point = point.add(i % 2 ? new Named(1, 2, "n") : new Point(0.5, 0.25));
console.log(point.x, point.y, point.length.toFixed(6), Point.made, new Named(1, 1, "a").add(point) instanceof Named);

function deep(n: number): number { return n === 0 ? 0 : 1 + deep(n - 1); }
console.log(deep(500));
function thrower(n: number): number { if (n === 0) throw new RangeError("bottom"); try { return thrower(n - 1) + 1; } finally { total++; } }
try { thrower(30); } catch (error: any) { console.log(error.message, total); }
function many(...all: number[]): number { return all.length + arguments.length; }
console.log(many(1, 2, 3), many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20));
function* steps(n: number): Generator<number, void, any> { for (let i = 0; i < n; i++) { const got = yield i * i; if (got) console.log("got", got); } }
const running = steps(4);
console.log([...steps(4)], running.next().value, running.next("a").value);
async function later(n: number): Promise<number> { let s = 0; for (let i = 0; i < n; i++) s += await Promise.resolve(i); return s; }
later(10).then((value) => { console.log("later", value); return later(-1); }).then((value) => console.log(value));
