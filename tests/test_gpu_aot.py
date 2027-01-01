#!/usr/bin/env python3
"""Exercise both GPU AOT entry points with the Linux package runner."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / 'build/ziran-compile'


def compile_gpu(*args, explicit=True, cached=False, **settings):
    result = subprocess.run([COMPILER, *args, *(['--gpu'] if explicit else [])], cwd=ROOT, text=True, capture_output=True,
                            env=dict(os.environ, ZIRAN_ROOT=str(ROOT), **settings))
    if settings:
        assert result.returncode and next(iter(settings)) in result.stderr, result.stderr
        return
    assert not result.returncode, result.stderr
    if cached:
        assert 'reused AOT machine code' in result.stderr and 'code: write' not in result.stderr, result.stderr
        return
    counts = re.search(r'machine code for (\d+) of (\d+) functions', result.stderr)
    assert counts and int(counts[1]) > 0 and counts[1] == counts[2], result.stderr
    assert 'code: write' in result.stderr, result.stderr


def main():
    with tempfile.TemporaryDirectory(prefix='gpu-aot-') as work:
        package = Path(work) / 'build/app'
        (Path(work) / 'ziran.toml').write_text('name = "gpu-aot"\n')
        source = Path(work) / 'hello.c'
        source.write_bytes((ROOT / 'tests/benchmarks/gpu/hello.c').read_bytes())
        os.environ['XDG_CONFIG_HOME'] = work
        os.environ['XDG_CACHE_HOME'] = work + '/cache'
        os.environ['ZIRAN_ZX01_AOT_CACHE'] = '1'
        marker = Path(work) / 'ziran/gpu-aot'
        marker.parent.mkdir()
        marker.touch()
        compile_gpu('package', source, '-o', package, explicit=False)
        config = json.loads((package / 'launch.json').read_text())
        image = package / config['image']
        library = package / config['aot']
        original = image.read_bytes()
        build = ['build', image, '--target', 'aot', '-o', library]
        for mode in ('package', 'build', 'repeat'):
            if mode != 'package':
                compile_gpu(*build, explicit=mode == 'repeat', cached=mode == 'repeat')
            assert image.read_bytes() == original
            profile = package / f"{mode}.profile"
            run = subprocess.run(['./ziran-run', '--config', 'launch.json', image.name],
                                 cwd=package, check=True, text=True, capture_output=True,
                                 env=dict(os.environ, ZIRAN_ZX01_TRAIN=str(profile)))
            assert profile.read_text().splitlines()[1] == hashlib.sha256(original).hexdigest()
            assert run.stdout == '1083855598\n', run.stdout
            print(mode, 'passed')
        whole = library.read_bytes()
        library.write_bytes(b'broken')
        compile_gpu(*build)
        assert library.read_bytes() == whole
        library.unlink()
        compile_gpu(*build, ZIRAN_ZX01_PROFILE='unsupported')
        assert not library.exists()
        refused = Path(work) / 'refused'
        compile_gpu('package', source, '-o', refused, ZIRAN_ZX01_PROFILE='unsupported')
        assert not refused.exists()
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_GPU='missing-test-device')
        failed = subprocess.run([COMPILER, *build], cwd=ROOT, env=env, capture_output=True)
        assert failed.returncode and b'missing-test-device' in failed.stderr
        assert not library.exists()
        for flags in (['--no-gpu'], []):
            if not flags:
                marker.unlink()
            cpu = subprocess.run([COMPILER, *build, *flags], cwd=ROOT, env=env,
                                 check=True, capture_output=True)
            assert library.is_file() and b'gpu:' not in cpu.stderr
            library.unlink()
        print('GPU default, failure, CPU override and unset preference passed')


if __name__ == '__main__':
    main()
