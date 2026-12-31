"""Run extensionless C imports alongside their generated TypeScript views."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        (work / 'tsconfig.json').write_text(json.dumps({
            'compilerOptions': {'noEmit': True, 'strict': True, 'moduleResolution': 'bundler'},
            'files': ['main.ts'],
        }))
        (work / 'nested').mkdir()
        for stem, name, number in [('value', 'value', 19), ('nested/index', 'other', 23)]:
            (work / (stem + '.c')).write_text(f'int {name}(void) {{ return {number}; }}\n')
            (work / (stem + '.d.ts')).write_text(f'export declare function {name}(): number;\n')
        (work / 'main.ts').write_text('''import {value} from './value';
import {other} from './nested';
if (value() + other() !== 42) throw new Error('Incorrect C exports');
''')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'run', work / 'main.ts'],
                                cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result.stderr
    print('TypeScript imports executed both C implementations')


if __name__ == '__main__':
    main()
