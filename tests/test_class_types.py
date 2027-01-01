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
    (directory / 'part.ts').write_text('export class Part { x = 0; }\n')
    for member in MEMBERS:
        (directory / 'whole.ts').write_text(
            f'import {{ Part }} from "./part.ts";\nexport class Whole {{ {member} }}\n')
        (directory / 'main.ts').write_text(
            'import type { Whole } from "./whole.ts";\n'
            'export function main() { const w: Whole | null = null; console.log(w); }\n')
        assert output(directory, 'main.ts') == 'null\n', member
print('class types OK')
