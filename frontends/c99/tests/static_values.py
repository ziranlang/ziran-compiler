#!/usr/bin/env python3
"""Verify static values with current binaries in a caller-managed BUILD_DIR."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from check import native_output, static_values_output

PACKAGE = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', required=True, type=Path)
    parser.add_argument('--build-dir', required=True, type=Path)
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    build = args.build_dir.resolve(strict=True)
    compiler = build / 'ziran-compile'
    runner = build / 'ziran-run'
    env = dict(os.environ, ZIRAN_ROOT=str(sdk), MAKEFLAGS='-j1')

    def run(*command):
        result = subprocess.run(list(map(str, command)), cwd=sdk, env=env,
                                capture_output=True, text=True, timeout=180)
        if result.returncode:
            raise AssertionError((command, result.returncode, result.stdout, result.stderr))
        return result.stdout

    with tempfile.TemporaryDirectory(prefix='fixtures-', dir=build) as temporary:
        output = Path(temporary)
        env['TMPDIR'] = str(output)
        for name, source, expected in (
                ('static-values', PACKAGE / 'tests/static_values.c',
                 static_values_output(PACKAGE, output)),
                ('c99-frontend', PACKAGE / 'tests/main.c', native_output(PACKAGE, output))):
            image = output / (name + '.zx')
            native = output / (name + '.native')
            run(compiler, 'encode', source, '-o', image)
            assert image.read_bytes()[:4] == b'ZX01'
            run(sdk / 'spec/zx-spec/build/zx01-check', image)
            assert run(runner, image) == expected, name
            run(compiler, 'build', source, '--target', 'native', '-o', native)
            assert run(native) == expected, (name, 'native source')
            run(compiler, 'build', image, '--target', 'native', '-o', native)
            assert run(native) == expected, (name, 'native saved image')
            print(f'PASS {name}: validated saved ZX01, native source and native saved image')


if __name__ == '__main__':
    main()
