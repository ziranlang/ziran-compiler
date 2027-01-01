"""Exercise shared tree operations and file-specific comment rules on the SDK host."""
from pathlib import Path
import hashlib
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'
ENV = dict(os.environ, ZIRAN_ROOT=str(ROOT))


# Shared globals belong to the first of object.c and string-number.c.
OBJECT_CASES = {
    'classes.ts': '''const key = "answer" as const;
class Base {
  value = 1;
  get [key]() { return this.value; }
  set [key](v) { this.value = v; }
}
class Derived extends Base {}
const d = new Derived();
d[key] = 42;
console.log(d[key]);
''',
    'patterns.js': '''const pattern = /[0-9]+/;
const key = "exec";
console.log(pattern[key]("x42")[0]);
''',
    'object-json.ts': 'class A {} console.log(new A().constructor.name, [1, 2].join("-"));',
}
OBJECT_CASES['number-first.js'] = 'Math.random();\n' + OBJECT_CASES['patterns.js']


def check(work):
    def build(filename, text, expected=None, *, error=None):
        source = work / filename
        source.write_text(text)
        image = work / (filename + '.zx')
        result = subprocess.run([HOST, 'source', source, '-o', image], cwd=ROOT,
                                env=ENV, capture_output=True, text=True, timeout=30)
        if error:
            assert result.returncode and not image.exists() and error in result.stderr, result.stderr
            return
        assert not result.returncode, result.stderr
        subprocess.run([ROOT / 'spec/zx-spec/build/zx01-check', image], check=True,
                       stdout=subprocess.DEVNULL, timeout=30)
        output = subprocess.check_output([ROOT / 'build/ziran-run', image], cwd=ROOT,
                                         env=ENV, timeout=30)
        assert output == expected, (filename, output)
        print(filename, hashlib.sha256(image.read_bytes()).hexdigest())

    build('script.js', '#!/bin/js\n<!-- ignored\n--> ignored\nconsole.log(42)\n', b'42\n')
    build('module.mjs', '#!/bin/js\nconsole.log(42)\n', b'42\n')
    build('escapes.ts', r'''const \u0061 = "\xFF\u20ac\u{1f600}";
console.log(`${a}é`, "a\0b".length, "", "tail");
''', 'ÿ€😀é 3  tail\n'.encode())
    build('bad-escape.ts', r'console.log("\xG0");', error='TS1125:')
    build('invalid.mjs', '<!-- ignored\nconsole.log(42)\n', error='TS1003:')
    build('invalid.jsx', '#!/bin/js\nconsole.log(42)\n', error='TS1127:')
    build('invalid.ts', 'type number = string;\n', error='TS2457:')
    (work / 'items.ts').write_text('export const z = 2; export const a = 40;\n')
    build('namespace.ts', 'import * as ns from "./items.js";\n'
          'console.log(Object.keys(ns).join(","), ns.a + ns.z);\n', b'a,z 42\n')
    for name, text in OBJECT_CASES.items():
        build(name, text, b'A 1-2\n' if name == 'object-json.ts' else b'42\n')
    build('patterns.py', '''import re
values = {"n": "x42"}
print(re.search("[0-9]+", values["n"]).group(0))
''', b'42\n')
    build('receiver.py', '''class Counter:
    def add(self, x):
        return x + 1
fn = Counter().add
print(fn(41))
''', b'42\n')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='tree-boundaries-') as directory:
        check(Path(directory))
