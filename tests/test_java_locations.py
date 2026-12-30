#!/usr/bin/env python3
"""Check Java source mapping across many blocks of generated locations."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory(prefix='java-locations-') as work:
        source = Path(work) / 'Broken.java'
        image = source.with_suffix('.zx')
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT))
        for line in (2, 40, 123, 299):
            methods = []
            for i in range(2, 302):
                value = '"text"' if i == line else '3*2'
                methods.append(f'static int f{i}(){{return {value};}}\n')
            source.write_text('public class Broken {\n' + ''.join(methods) + '}\n')
            result = subprocess.run([ROOT / 'build/ziran-compile', 'build', source, '-o', image],
                                    env=env, capture_output=True, text=True)
            assert result.returncode == 1 and not image.exists(), result.stderr
            assert f'Broken.java:{line}:' in result.stderr, result.stderr
        print('PASS Java diagnostic locations across generated source blocks')


if __name__ == '__main__':
    main()
