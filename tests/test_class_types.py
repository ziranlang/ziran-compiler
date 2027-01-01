"""The types of classes that share a name with an interface or come by import type."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]

MERGED = [
    'class C { foo: string = "a"; }\ninterface C { bar?: number; }',
    'interface C { bar?: number; }\nclass C { foo: string = "a"; }',
]
MERGED_MAIN = '''
export function main() { const c: C = new C(); console.log(c.foo, c.bar === undefined); }
'''

# The type of a class whose members name what its own module imports.
MEMBERS = [
    'at: Part | null = null;',
    'at(): Part { return new Part(); }',
    'at(x: Part): void { }',
    'at: Part[] = [];',
    'at = new Part();',
    'get at(): Part { return new Part(); }',
]

PLAIN = '''#include <ziran_value.h>
static void zx_module_init(void) {
  zxv_type_source("export interface Plain { width: number }\\n"
                  "export type Map = Plain;\\nexport declare const plain: Map;\\n");
  zx_value plain = zxv_object();
  zxv_set(plain, zxv_string("width"), zxv_number(3));
  zxv_export("plain", plain);
}
'''
TABLE = '''#include <ziran_value.h>
static zx_value table(zx_value self, zx_value args) { return zxv_null(); }
static void zx_module_init(void) {
  zxv_type_source("import type { Plain } from \\"./plain.c\\";\\n"
                  "export declare function table(key: Plain): Map<string, number> | null;\\n");
  zxv_export("table", zxv_bind(table, zxv_undefined()));
}
'''


def run(directory, *arguments):
    environment = dict(os.environ, ZIRAN_ROOT=str(ROOT))
    return subprocess.run(arguments, cwd=directory, env=environment, timeout=60,
                          capture_output=True, text=True)


def output(directory, source):
    built = run(directory, ROOT / 'build/ziran-compile', 'build', source, '-o', 'out.zx')
    assert built.returncode == 0, built.stderr
    ran = run(directory, ROOT / 'build/ziran-run', 'out.zx')
    assert ran.returncode == 0, ran.stderr
    return ran.stdout


with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as name:
    directory = Path(name)
    for source in MERGED:
        (directory / 'merged.ts').write_text(source + MERGED_MAIN)
        assert output(directory, 'merged.ts') == 'a true\n'
    # A library's type with arguments is not the program's own type of the same name.
    (directory / 'plain.c').write_text(PLAIN)
    (directory / 'table.c').write_text(TABLE)
    (directory / 'both.ts').write_text(
        'export { plain } from "./plain.c";\nexport { table } from "./table.c";\n')
    built = run(directory, ROOT / 'build/ziran-compile', 'build', 'both.ts', '-o', 'both.zx')
    assert built.returncode == 0, built.stderr
    (directory / 'main.ts').write_text(
        'import { plain, table } from "./both.zx";\nexport function main() {\n'
        '  const n: Map<string, number> | null = table(plain);\n'
        '  console.log(n, plain.width);\n}\n')
    assert output(directory, 'main.ts') == 'null 3\n'
    (directory / 'part.ts').write_text('export class Part { x = 0; }\n')
    for member in MEMBERS:
        (directory / 'whole.ts').write_text(
            f'import {{ Part }} from "./part.ts";\nexport class Whole {{ {member} }}\n')
        (directory / 'main.ts').write_text(
            'import type { Whole } from "./whole.ts";\n'
            'export function main() { const w: Whole | null = null; console.log(w); }\n')
        assert output(directory, 'main.ts') == 'null\n', member
print('class types OK')
