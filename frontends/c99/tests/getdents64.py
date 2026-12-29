#!/usr/bin/env python3
"""Compare Linux directory records to a saved ZX image, optionally with Xcode's parser."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

FIXTURE = Path(__file__).resolve().with_suffix('.c')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=FIXTURE.parents[5])
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--xcode', type=Path, help='Xcode codex-rs source directory')
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    build = (args.build_dir or sdk / 'build').resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix='getdents64-') as tmp:
        work = Path(tmp)
        env = dict(os.environ, ZIRAN_ROOT=str(sdk), XDG_CACHE_HOME=tmp)
        source = FIXTURE
        if args.xcode:
            consumer = args.xcode.resolve(strict=True) / 'utils/pty/src/linux_fds.c'
            source = work / 'main.c'
            source.write_text(f'#include "{os.path.relpath(consumer, work)}"\n'
                              '#define TEST_XCODE\n'
                              f'#include "{os.path.relpath(FIXTURE, work)}"\n')

        def run(*command):
            result = subprocess.run(command, env=env, cwd=work, stdout=subprocess.PIPE,
                                    text=True, timeout=60)
            if result.returncode:
                raise RuntimeError((command, result.returncode, result.stdout[:1000]))
            return result.stdout

        run(os.environ.get('CC', 'cc'), '-std=c99', '-O2', source, '-o', 'native')
        expected = run('./native')
        image = work / 'records.zx'
        run(build / 'ziran-compile', 'encode', source, '-o', image)
        run(sdk / 'spec/zx-spec/build/zx01-check', image)
        actual = run(build / 'ziran-run', image)
        if expected != actual:
            raise AssertionError((expected, actual))
        print('PASS native and validated saved ZX', actual.strip())


if __name__ == '__main__':
    main()
