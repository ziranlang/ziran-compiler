"""A class imported only for its type still needs method scopes for inference."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    (work / 'box.ts').write_text('''export class Box {
  value = 1;
  read(offset: number) {
    const result = this.value + offset;
    return result;
  }
  current() { return this.value; }
}
''')
    for result_type in ('number', 'string'):
        (work / 'main.ts').write_text(f'''import type {{ Box }} from "./box.ts";
export function read(box: Box): {result_type} {{ return box.read(box.current()); }}
''')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'build', 'main.ts', '-o', 'main.zx'],
                                cwd=work, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        if result_type == 'number':
            assert result.returncode == 0, result.stderr
        else:
            assert result.returncode == 1 and 'main.ts:2:' in result.stderr, result
