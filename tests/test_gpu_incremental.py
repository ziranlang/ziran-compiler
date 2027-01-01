#!/usr/bin/env python3
"""Compare edited GPU AOT outputs with fresh, uncached generation."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory(prefix='gpu-edits-') as work:
        folder = Path(work)
        source = folder / 'app.c'
        image = folder / 'app.zx'
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=work)
        compiler = ROOT / 'build/ziran-compile'

        def build(cached):
            out = folder / ('build/edited.so' if cached else 'clean.so')
            result = subprocess.run([compiler, 'build', image, '--target', 'aot', '--gpu', '-o', out],
                                    cwd=ROOT, env=dict(env, ZIRAN_ZX01_AOT_CACHE=str(int(cached))),
                                    check=True, capture_output=True, text=True)
            return out.read_bytes(), result.stderr

        for i, expression in enumerate(['x + 13', 'x + 17', 'x ^ 17', 'x * x + 1234']):
            source.write_text('#include <stdio.h>\n'
                              'static unsigned twice(unsigned x) { return x * 2; }\n'
                              f'static unsigned mix(unsigned x) {{ return {expression}; }}\n'
                              'int main(void) { unsigned s = 0; for (unsigned i=0;i<50;i++) '
                              's+=mix(twice(i)); printf("%u\\n",s); return 0; }\n')
            subprocess.run([compiler, 'build', source, '-o', image], cwd=ROOT, env=env, check=True)
            edited, log = build(True)
            clean, _ = build(False)
            assert edited == clean, expression
            match = re.search(r'reused (\d+) of (\d+) function encodings', log)
            if i == 1:
                assert match and 0 < int(match[1]) < int(match[2]), log
            if i == 3:
                assert not match, log
            print(expression, match[0] if match else 'fresh', 'matched uncached library')
            if i == 2:
                kept, = (folder / 'build/parts/linux').glob('*/library.code')
                kept.write_bytes(b'invalid record')


if __name__ == '__main__':
    main()
