#!/usr/bin/env python3
"""Exercise the Vulkan cache independently of the SDK and driver disk caches."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory(prefix='gpu-pipeline-') as work:
        folder = Path(work)
        cache = folder / 'ziran-vulkan'
        image = folder / 'test.zx'
        compiler = ROOT / 'build/ziran-compile'
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_GPU_CACHE_HOME=work,
                   ZIRAN_ZX01_AOT_CACHE='0')
        subprocess.run([compiler, 'build', 'tests/benchmarks/gpu/hello.c', '-o', image],
                       cwd=ROOT, env=env, check=True)
        for phase in ('cold', 'warm', 'repair'):
            output = folder / f'{phase}.so'
            result = subprocess.run([compiler, 'build', image, '--target', 'aot', '--gpu', '-o', output],
                                    cwd=ROOT, env=dict(env, XDG_CACHE_HOME=str(folder / phase)),
                                    check=True, capture_output=True, text=True)
            print(phase, next(line for line in result.stderr.splitlines() if line.startswith('gpu: programs')))
            assert 'code: write' in result.stderr
            entries = {p: p.stat().st_mtime_ns for p in cache.glob('*.bin')}
            if phase == 'cold':
                assert entries, 'Vulkan driver did not export pipelines'
                first = entries
            else:
                assert output.read_bytes() == (folder / 'cold.so').read_bytes()
            if phase == 'warm':
                assert entries == first
                broken = next(iter(entries))
                broken.write_bytes(b'corrupt cache entry' * 8)
            if phase == 'repair':
                assert not broken.read_bytes().startswith(b'corrupt')


if __name__ == '__main__':
    main()
