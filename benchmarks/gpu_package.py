#!/usr/bin/env python3
"""Time complete Linux packages with fresh AOT code and validate every example entry."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[3]
EXAMPLE = ROOT / 'examples/python-libs'
sys.path.insert(0, str(EXAMPLE))
from run_support import execute, private_dialogs


def verify(package, env):
    launch = json.loads((package / 'launch.json').read_text())
    assert launch['aot'] == 'program.so'
    log = package / 'run.log'
    command = private_dialogs(['./ziran-run', '--config', 'launch.json', launch['image']])
    status = execute(command, log, package, env)
    output = log.read_text()
    expected = {f'PASS {item["module"]} -> modules/{item["source"]}'
                for item in json.loads((EXAMPLE / 'inventory.json').read_text())}
    if status or {line for line in output.splitlines() if line.startswith('PASS ')} != expected:
        sys.exit(f'package failed ({status})\n{output[-1200:]}')
    print(f'{len(expected)} entries passed', flush=True)
    return (package / launch['image']).read_bytes(), output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runs', type=int, default=3)
    options = parser.parse_args()
    if options.runs < 1:
        parser.error('expected at least one pair')
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_ZX01_AOT_CACHE='0', HARMONY_DESKTOP_RECOVERY='0')
    for key in ('DISPLAY', 'WAYLAND_DISPLAY', 'XAUTHORITY', 'DBUS_SESSION_BUS_ADDRESS'):
        env.pop(key, None)
    times = {'gpu': [], 'llvm': []}
    reference = None
    for index in range(options.runs):
        for backend in (reversed(times) if index % 2 else times):
            with tempfile.TemporaryDirectory(prefix='gpu-package-') as folder:
                package = Path(folder) / 'app'
                cmd = [ROOT / 'build/ziran-compile', 'package', EXAMPLE / 'main.c', '-o', package]
                if backend == 'gpu':
                    cmd.append('--gpu')
                start = time.monotonic()
                build = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True)
                elapsed = time.monotonic() - start
                if build.returncode:
                    sys.exit(build.stderr[-1600:])
                if backend == 'gpu':
                    match = re.search(r'machine code for (\d+) of (\d+) functions', build.stderr)
                    if not match or match[1] != match[2] or int(match[1]) == 0:
                        sys.exit(build.stderr)
                    print(match[0], flush=True)
                print(f'{backend} {elapsed:.3f} s', flush=True)
                result = verify(package, env)
                if reference is not None and reference != result:
                    sys.exit('different portable image or program output')
                reference = result
                times[backend].append(elapsed)
    print(f"Median speedup {statistics.median(times['llvm']) / statistics.median(times['gpu']):.2f}x")


if __name__ == '__main__':
    main()
