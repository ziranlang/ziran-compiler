"""What a program takes from its files, and what two images can share."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
ENV = dict(os.environ, ZIRAN_ROOT=str(ROOT))

# Both images use the same C files of Ziran, and those share errno.
LIBRARY = '''export function names(o: any): string {
  return Object.getOwnPropertyNames(o).join(",") + Object.keys(o).length;
}
'''
USER = '''import { names } from "./library.zx";
console.log(names({ a: 1 }), Object.getOwnPropertyNames({ q: 1 }).length);
'''

# The pattern is in a helper, and nothing else of the first file with patterns is used.
PATTERN = '''public class Main {
  public static void main(String[] args) {
    String text = "abc123";
    System.out.println(text.matches("[a-z]+[0-9]+") + " " + text.matches("[a-z]+"));
  }
}
'''

UNUSED = '''public class Main {
  public static void main(String[] args) { System.out.println(new Parts.Used().asked()); }
}
'''
# The program's own file shows all its classes to a host; other files show none.
PARTS = '''class Parts {
  static class Lost { String neverAsked() { return "never"; } }
  static class Used { String asked() { return "used"; } }
}
'''


# `instanceof` follows the parents of a value as they are when it runs.
INSTANCES = '''class A { x = 1; }
class B extends A { y = 2; }
class C { z = 3; }
const t = (v: any): string =>
  [v instanceof A, v instanceof B, v instanceof C].map((b) => (b ? "1" : "0")).join("");
const all = (list: any[]): void => console.log(list.map(t).join(" "));
all([null, undefined, 5, "s", true, Symbol("a"), 5n, {}, [], () => 1, new Map(), B]);
all([new A(), new B(), new C(), Object.create(new B()), Object.create(null), A.prototype,
  B.prototype, B]);
const o: any = {}, q: any = new A();
Object.setPrototypeOf(o, B.prototype);
Object.setPrototypeOf(q, C.prototype);
all([o, q]);
all([new Proxy(new B(), {}), new Proxy({}, { getPrototypeOf: () => C.prototype })]);
'''


def run(*command, cwd):
    result = subprocess.run(command, cwd=cwd, env=ENV, capture_output=True, text=True,
                            stdin=subprocess.DEVNULL, timeout=60)
    assert not result.returncode, result.stderr + result.stdout
    return result.stdout


def program(root, name, text):
    (root / name).write_text(text)
    run(ROOT / 'build/ziran-compile', 'source', name, '-o', 'main.zx', cwd=root)
    return run(ROOT / 'build/ziran-run', 'main.zx', cwd=root)


def test_linked_parts():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        (root / 'library.ts').write_text(LIBRARY)
        run(ROOT / 'build/ziran-compile', 'build', 'library.ts', '--target', 'zx',
            '-o', 'library.zx', cwd=root)
        assert program(root, 'main.ts', USER) == 'a1 1\n'
        assert program(root, 'Main.java', PATTERN) == 'true false\n'
        (root / 'Parts.java').write_text(PARTS)
        assert program(root, 'Main.java', UNUSED) == 'used\n'
        image = json.loads(run(ROOT / 'build/ziran-compile', 'inspect', 'main.zx',
                               '--details', cwd=root))
        names = ' '.join(f['name'] for f in image['functionTable'])
        assert '>asked' in names and 'neverAsked' not in names, names
        assert program(root, 'main.ts', INSTANCES) == (
            '000 000 000 000 000 000 000 000 000 000 000 000\n'
            '100 110 001 110 000 000 100 000\n110 001\n110 001\n')


if __name__ == '__main__':
    test_linked_parts()
