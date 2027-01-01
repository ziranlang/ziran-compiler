"""Generic classes that name each other, and calls whose types follow from their place."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]

# Each class gives the other two with arguments of its own, and itself before it is read.
CLASSES = '''function early(): Box<string> { return new Box<string>("b"); }
class Box<T> {
  constructor(public value: T) {}
  same(): Box<T> { return this; }
  get(): T { return this.value; }
  row<R>(make: (value: T) => R): Row<R> { return new Row<R>([make(this.value)]); }
  pair<B>(other: B): Pair<T, B> { return new Pair<T, B>(this.value, other); }
}
class Row<T> {
  constructor(public items: T[]) {}
  box(): Box<T> { return new Box<T>(this.items[0]!); }
  boxes(): Row<Box<T>> { return new Row<Box<T>>(this.items.map((item) => new Box<T>(item))); }
  pairs<B>(other: B): Row<Pair<T, B>> { return new Row<Pair<T, B>>(this.items.map((item) => new Pair<T, B>(item, other))); }
}
class Pair<A, B> {
  constructor(public a: A, public b: B) {}
  turned(): Pair<B, A> { return new Pair<B, A>(this.b, this.a); }
  both(): Box<Row<A | B>> { return new Box<Row<A | B>>(new Row<A | B>([this.a, this.b])); }
  left(): Row<A> { return new Row<A>([this.a]); }
}
export function main() {
  const first = early(), text: string = first.same().get(), size: number = first.row((value: string) => value.length).box().get();
  const turned = new Row<number>([4, 5]).pairs("x").boxes().items[1]!.get().turned();
  const name: string = turned.a, count: number = turned.b;
  console.log(text, size + 1, name, count, turned.both().get().items.length, turned.left().box().pair(true).b);
}
'''

NESTED = '''interface Gather<T, A, R> { start(): A; add(all: A, value: T): void; end(all: A): R; }
class Flow<T> {
  constructor(private values: T[]) {}
  gather<R, A>(how: Gather<T, A, R>): R { const all = how.start(); for (const value of this.values) how.add(all, value); return how.end(all); }
}
class Into {
  static list<T>(): Gather<T, T[], T[]> { return { start: () => [] as T[], add: (all: T[], value: T) => { all.push(value); }, end: (all: T[]) => all }; }
}
function empty<T>(how: Gather<T, T[], T[]>): T[] { return how.end(how.start()); }
function one<T>(value: T, how: Gather<T, T[], T[]>): T[] { const all = how.start(); how.add(all, value); return how.end(all); }
'''

NESTED_MAIN = '''export function main() {
  const words: string[] = new Flow<string>(["a", "bc"]).gather(Into.list());
  const none: string[] = empty(Into.list()), size: number = one(3, Into.list())[0]! + 1;
  console.log(words.join(), none.length, size);
}
'''

OPERATIONS = '''class Label {
  set(value: number): number; set(value: string): string; set(value: boolean): boolean; set(value: string[]): string[];
  set(value: any): any { return value; }
}
function text(value: number): string { return "t" + value; }
function count(): number { return 3; }
function yes(): boolean { return count() > 2; }
function words(): string[] { return ["p", "q"]; }
function later(label: Label, given: string | null): string { return label.set(given ? given + text(6) : text(7)); }
export function main() {
  const l = new Label(); let kept: string;
  const a: string = l.set("x" + text(1)), b: string = l.set(`${count()}y`), c: string = l.set(yes() ? text(2) : "no");
  const d: boolean = l.set(!yes()), e: boolean = l.set(count() > 3), g: boolean = l.set(yes() && yes());
  const h: string = l.set(typeof count()), i: number = l.set(-count()), j: string = l.set(kept = text(4));
  const k: string = l.set(text(5) || "none"), m: string[] = l.set(yes() ? words() : []);
  console.log(a, b, c, d, e, g, h, i, j, k, m.length, kept, later(l, "s"), later(l, null));
}
'''

# Unions as arguments, and an alias that holds lists of itself, in any order and place.
ALIASES = '''interface Style { flex?: number; }
type Styles<T> = T | null | undefined | Styles<T>[];
interface Props { style?: Styles<Style>; either: Keep<string | number>; }
class Keep<T> { constructor(public value: T) {} keep(): Keep<T[]> { return new Keep<T[]>([this.value]); } }
function flat(style: Styles<Style>): number { return Array.isArray(style) ? style.reduce((n: number, s) => n + flat(s), 0) : style ? style.flex ?? 0 : 0; }
function view(props: Props): string { return flat(props.style) + String(props.either.keep().value); }
export function main() {
  const style: Styles<Style> = [{ flex: 1 }, null, [{ flex: 2 }]], either: Keep<number | string> = new Keep<string | number>("k");
  const again: Styles<Style> | undefined = ({ style, either } as Props).style;
  console.log(view({ style, either }), view({ style: again, either }), flat(again));
}
'''


def compiled(text, work):
    source = work / 'main.ts'
    source.write_text(text)
    return subprocess.run([ROOT / 'build/ziran-compile', 'build', source, '-o', work / 'main.zx'],
                          env=dict(os.environ, ZIRAN_ROOT=str(ROOT)), capture_output=True, text=True, timeout=60)


def run(text, output):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        result = compiled(text, work)
        assert result.returncode == 0, result.stderr
        found = subprocess.check_output([ROOT / 'build/ziran-run', work / 'main.zx'], text=True,
                                        env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
        assert found == output, found


def refused(text, right, wrong, code):
    assert right in text, right
    with tempfile.TemporaryDirectory() as directory:
        result = compiled(text.replace(right, wrong), Path(directory))
        assert result.returncode and code in result.stderr, (wrong, result.stderr)


def main():
    run(CLASSES, 'b 2 x 5 2 true\n')
    refused(CLASSES, 'text: string = first', 'text: number = first', 'TS2322')
    refused(CLASSES, 'const name: string', 'const name: number', 'TS2322')
    refused(CLASSES, 'both(): Box<Row<A | B>>', 'both(): Box<Row<A>>', 'TS2322')
    run(NESTED + NESTED_MAIN, 'a,bc 0 4\n')
    refused(NESTED + NESTED_MAIN, 'const words: string[]', 'const words: number[]', 'TS2322')
    refused(NESTED + NESTED_MAIN, 'size: number', 'size: string', 'TS2322')
    run(OPERATIONS, 'xt1 3y t2 false false true number -3 t4 t5 2 t4 st6 t7\n')
    refused(OPERATIONS, 'const d: boolean', 'const d: string', 'TS2322')
    refused(OPERATIONS, '[] = l.set(yes() ? words() : [])', '[] = l.set(yes() ? [words()] : [])', 'TS2769')
    run(ALIASES, '3k 3k 3\n')
    refused(ALIASES, 'either: Keep<number | string> =', 'either: Keep<number | boolean> =', 'TS2322')
    print('Generic classes, nested generic calls and overloaded operations passed')


if __name__ == '__main__':
    main()
