#!/usr/bin/env python3
"""Compare Linux and validated saved ZX metadata, optionally with Xcode sources."""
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
    cases = [('statx', None, None)]
    if args.xcode:
        root = args.xcode.resolve(strict=True)
        cases += [('uds', 'TEST_UDS', root / 'uds/src/socket_path.c'),
                  ('exec-server', 'TEST_EXEC_SERVER', root / 'exec-server/src/linux_files.c'),
                  ('rollout', 'TEST_ROLLOUT', root / 'rollout/src/list_files.c')]
    with tempfile.TemporaryDirectory(prefix='statx-') as tmp:
        work = Path(tmp)
        env = dict(os.environ, ZIRAN_ROOT=str(sdk), XDG_CACHE_HOME=tmp)

        def run(*command):
            result = subprocess.run(command, env=env, cwd=work, stdout=subprocess.PIPE,
                                    text=True, timeout=90)
            if result.returncode:
                raise RuntimeError((command, result.returncode, result.stdout[:1000]))
            return result.stdout

        for name, macro, consumer in cases:
            source = FIXTURE
            if consumer:
                source = work / (name + '.c')
                inputs = [consumer]
                if name == 'rollout':
                    inputs.append(consumer.with_name('rollout_file_name.c'))
                includes = ''.join(f'#include "{os.path.relpath(path, work)}"\n' for path in inputs)
                source.write_text(includes + f'#define {macro}\n'
                                  f'#include "{os.path.relpath(FIXTURE, work)}"\n')
            image = work / (name + '.zx')
            run(os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-ffunction-sections',
                '-Wl,--gc-sections', source, '-o', 'native')
            expected = run('./native')
            run(build / 'ziran-compile', 'encode', source, '-o', image)
            run(sdk / 'spec/zx-spec/build/zx01-check', image)
            actual = run(build / 'ziran-run', image)
            if actual != expected:
                raise AssertionError((name, expected, actual))
            print(f'PASS {name} native and validated saved ZX', flush=True)


if __name__ == '__main__':
    main()
