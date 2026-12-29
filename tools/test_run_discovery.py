#!/usr/bin/env python3
"""Exercise first and repeated Linux launches, including same-path changes."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'


def main():
    if not sys.platform.startswith('linux'):
        return
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        apps = work / 'apps'
        apps.mkdir()
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_APPS_ROOT=str(apps),
                   XDG_CACHE_HOME=folder)
        source = work / 'program.c'
        image = work / 'program.zx'

        def marker():
            digest = hashlib.sha256(image.read_bytes()).hexdigest()
            key = hashlib.sha256(('ziran-provider-scan-1:' + digest).encode()).hexdigest()
            return apps / 'verified' / key

        def launch():
            return subprocess.run([HOST, 'run', image], cwd=ROOT, env=env,
                                  capture_output=True, timeout=120)

        # Keep the path and length identical while the output changes. Each
        # program calls into the host from a non-initializer function.
        for value in (11, 12):
            source.write_text('#include <stdio.h>\n' + ''.join(
                f'unsigned f{i}(unsigned x) {{ return x + {i}u; }}\n' for i in range(3000)) +
                f'int main(void) {{ unsigned x = {value};\n' + ''.join(
                    f'x = f{i}(x);\n' for i in range(3000)) +
                'printf("%u\\n", x); return 0; }\n')
            subprocess.run([HOST, 'build', source, '-o', image], cwd=ROOT, env=env, check=True)
            assert image.stat().st_size >= 256 * 1024
            assert not marker().exists()
            for _ in range(2):
                result = launch()
                assert result.returncode == 0, result.stderr
                assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                assert marker().is_file()
        with image.open('ab') as out:
            out.write(b'bad')
        assert launch().returncode != 0
        assert not marker().exists()
    print('PASS repeated provider discovery, changed content and rejected image')


if __name__ == '__main__':
    main()
