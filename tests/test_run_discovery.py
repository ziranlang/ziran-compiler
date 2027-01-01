#!/usr/bin/env python3
"""Exercise first and repeated Linux launches, including same-path changes."""
import os
from pathlib import Path
import struct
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
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=folder, ZIRAN_HOT_CODE='0')
        source = work / 'program.c'
        image = work / 'build/program.zx'
        image.parent.mkdir()
        known = image.with_name('program.zx.code')

        def parts():
            """Where the data of each part lies in the file that launches keep."""
            data, at, found = known.read_bytes(), 128, {}
            while at < len(data):
                size, = struct.unpack_from('<Q', data, at + 240)
                found[data[at:at + 16].rstrip(b'\0').decode()] = at + 256, size
                at += 256 + (size + 63 & ~63)
            return data, found

        def part(name):
            data, found = parts()
            at, size = found[name]
            return data[at:at + size]

        def launch():
            return subprocess.run([HOST, 'run', image], cwd=ROOT, env=env,
                                  capture_output=True, timeout=120)

        # Keep the path and length identical while the output changes. Each
        # program calls into the host from a non-initializer function.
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
            old = known.exists() and known.read_bytes()[8:72]
            for _ in range(2):
                result = launch()
                assert result.returncode == 0, result.stderr
                assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                assert {'scan', 'references'} <= set(parts()[1]) and known.read_bytes()[8:72] != old
            # A large regular file uses a sealed descriptor. Streaming the same
            # bytes still goes through the normal stdin image reader.
            streamed = subprocess.run([HOST, 'run', '-'], cwd=ROOT, env=env,
                                      input=image.read_bytes(), capture_output=True,
                                      timeout=120, check=True)
            assert streamed.stdout == result.stdout
            index, listed = part('scan'), part('references')
            assert len(index) > 3000 // 8 and any(index), 'expected at least one provider function'
            # A damaged part is read again from the image and replaced. The list of names
            # comes first: without it the index is read.
            for damaged in (['references'], ['references', 'scan']):
                for offset in (0, 7, -1):
                    data, found = parts()
                    data = bytearray(data)
                    for name in damaged:
                        at, size = found[name]
                        data[at + offset % size] ^= 0x41
                    known.write_bytes(data)
                    result = launch()
                    assert result.returncode == 0, result.stderr
                    assert result.stdout == f'{sum(range(3000)) + value}\n'.encode()
                    assert (part('scan'), part('references')) == (index, listed), 'not repaired'
        with image.open('ab') as out:
            out.write(b'bad')
        assert launch().returncode != 0
    print('PASS repeated provider discovery, damaged indexes and lists, changed content and rejected image')


if __name__ == '__main__':
    main()
