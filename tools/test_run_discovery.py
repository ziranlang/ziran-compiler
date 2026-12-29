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

        def marker(kind='scan-3'):
            digest = hashlib.sha256(image.read_bytes()).hexdigest()
            key = hashlib.sha256((f'ziran-provider-{kind}:' + digest).encode()).hexdigest()
            return apps / 'verified' / key

        def launch():
            return subprocess.run([HOST, 'run', image], cwd=ROOT, env=env,
                                  capture_output=True, timeout=120)

        # Keep the path and length identical while the output changes. Each
        # program calls into the host from a non-initializer function.
        previous = None
        names = 'references-1'
        for value in (11, 12):
            source.write_text('#include <stdio.h>\n#include <ziran_value.h>\n'
                              'static int has_args(void) { return zxv_is_array(\n'
                              'zxv_call1(zxv_value_service("process"), zxv_null())); }\n' + ''.join(
                f'unsigned f{i}(unsigned x) {{ return x + {i}u; }}\n' for i in range(3000)) +
                f'int main(void) {{ if (!has_args()) return 1; unsigned x = {value};\n' + ''.join(
                    f'x = f{i}(x);\n' for i in range(3000)) +
                'printf("%u\\n", x); return 0; }\n')
            subprocess.run([HOST, 'build', source, '-o', image], cwd=ROOT, env=env, check=True)
            assert image.stat().st_size >= 256 * 1024
            assert not marker().exists() and not marker(names).exists()
            for _ in range(2):
                result = launch()
                assert result.returncode == 0, result.stderr
                assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                assert marker().is_file() and marker(names).is_file()
            # A large regular file uses a sealed descriptor. Streaming the same
            # bytes still goes through the normal stdin image reader.
            streamed = subprocess.run([HOST, 'run', '-'], cwd=ROOT, env=env,
                                      input=image.read_bytes(), capture_output=True,
                                      timeout=120, check=True)
            assert streamed.stdout == result.stdout
            record = marker().read_bytes()
            reader, index = record.split(b'\n', 1)
            assert len(index) > 3000 // 8 + 65
            assert any(index[:-65]), 'expected at least one provider function'
            damaged = [reader + b'\n', record[:-1], record + b'x',
                       b'?' + record[1:], reader + b'\n' + bytes(len(index) - 65) + index[-65:]]
            if previous is not None:
                damaged.append(previous)
            for bad in damaged:
                # The list of names comes first. Without it the index is read.
                marker(names).unlink()
                marker().write_bytes(bad)
                result = launch()
                assert result.returncode == 0, result.stderr
                assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                assert marker().read_bytes() == record, 'index was not repaired'
            previous = record
            listed = marker(names).read_bytes()
            for bad in (b'', listed[:-1], listed + b'x', b'?' + listed[1:],
                        listed[:len(listed) // 2] + b'?' + listed[len(listed) // 2 + 1:], record):
                marker(names).write_bytes(bad)
                result = launch()
                assert result.returncode == 0, result.stderr
                assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                assert marker(names).read_bytes() == listed, 'list was not repaired'
        with image.open('ab') as out:
            out.write(b'bad')
        assert launch().returncode != 0
        assert not marker().exists() and not marker(names).exists()
    print('PASS repeated provider discovery, damaged and swapped indexes and lists, changed content and rejected image')


if __name__ == '__main__':
    main()
