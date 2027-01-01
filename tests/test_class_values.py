"""Programs whose classes and interfaces are used before their own text is reached."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]

STATIC_ORDER = '''const log: string[] = [];
class K {
  static a = (log.push("a"), K.g() + 1);
  static { log.push("block " + typeof K.h); }
  static g(): number { return 3; }
  static #c = 5;
  static h(): number { return K.a + K.#n(); }
  static #n(): number { return K.#c; }
  static get p(): number { return K.a * 2; }
  static q = K.p + K.h();
}
export function main() { console.log(log.join(","), K.a, K.h(), K.q); }
'''

# The first import reads mid.ts for its types, the second one for its values.
TYPES_FIRST = {
    'main.ts': '''import type { Q } from "./q";
import { size } from "./mid";
export function main() {
  const q: Q = { m: { s: { x: 4 } } };
  console.log(size() + q.m.s.x);
}
''',
    'q.ts': 'import type { M } from "./mid"; export interface Q { m: M }',
    'mid.ts': 'import { Seq } from "./seq"; export interface M { s: Seq } '
              'export function size() { return Seq.size; }',
    'seq.ts': 'export interface Seq { x: number } class Impl { static size = 3; } '
              'export const Seq = Impl;'}

# A value that is written as unknown gives no narrower type to a generic function.
WRITTEN_UNKNOWN = '''function same<T>(value: T): T { return value; }
function store<T>(list: object, value: T): T { return value; }
export function main() {
  const list: unknown[] = [1];
  list[0] = store(list, null as unknown);
  console.log(list[0], same(2 as unknown), same("x" as string | null));
}
'''

# Every signature that returns `this` gives the type of the object, not the base.
OVERLOADED_THIS = '''
interface Output { add(text: string): this; add(name: string, text: string): this; }
interface Page extends Output { lines(): number; }
class Base { put(x: string): this; put(x: string, y: string): this; put(...a: string[]): this { return this; } }
class Child extends Base { size = 4; }
export function main() {
  let n = 0;
  const page = { add: () => { n++; return page; }, lines: () => n } as any as Page;
  console.log(page.add("a").add("b", "c").lines(), new Child().put("a", "b").size);
}
'''

# An argument that assigns has the type of its value, and the time to check a chain of
# calls grows with its length.
CALLS = '''
class A { a = 1; } class B { b = 2; }
class Api { over(x: A): string; over(x: B): boolean; over(x: any): any { return x instanceof A ? "A" : true; } }
class Text {
  all = ""; longer?: Text;
  append(x: string): this; append(x: boolean): this; append(x: any): this { this.all += x; return this; }
}
export function main() {
  const api = new Api(), text = new Text(), b = new B(); let a: A | null = null;
  const name: string = api.over(a = new A());
  text%s;
  console.log(name, a.a, text.append("!").longer?.append("?").all, text.all.length);
}
''' % ('.append(api.over(b))' * 60)


def run(files, output):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for name, text in files.items():
            (work / name).write_text(text)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT))
        entry = next(iter(files))
        subprocess.run([ROOT / 'build/ziran-compile', 'build', work / entry, '-o', work / 'main.zx'],
                       env=env, check=True, capture_output=True, text=True, timeout=60)
        found = subprocess.check_output([ROOT / 'build/ziran-run', work / 'main.zx'], env=env, text=True)
        assert found == output, (entry, found)


def main():
    run({'main.ts': STATIC_ORDER}, 'a,block function 4 9 17\n')
    untyped = STATIC_ORDER.replace(': number', '').replace(': string[]', '')
    run({'main.js': untyped}, 'a,block function 4 9 17\n')
    run(TYPES_FIRST, '7\n')
    run({'main.ts': WRITTEN_UNKNOWN}, 'null 2 x\n')
    run({'main.ts': OVERLOADED_THIS}, '2 4\n')
    run({'main.ts': CALLS}, 'A 1 undefined 241\n')
    print('Class and interface value checks passed')


if __name__ == '__main__':
    main()
