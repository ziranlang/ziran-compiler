#!/usr/bin/env python3
"""Profile a large Java input. Use a fresh process for each peak RSS reading."""
import argparse
import collections
import hashlib
import json
import os
from pathlib import Path
import resource
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('source', type=Path)
parser.add_argument('--gpu', action='store_true')
args = parser.parse_args()
root = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory() as folder:
    image = Path(folder) / 'app.zx'
    command = [root / 'build/ziran-compile', 'build', args.source, '-o', image]
    if args.gpu:
        command.append('--gpu')
    start = time.monotonic()
    p = subprocess.run(command, capture_output=True, text=True,
                       env=dict(os.environ, ZIRAN_ROOT=str(root), ZIRAN_COMPILER_PROFILE='1'))
    print(f'{time.monotonic()-start:.3f} s, {resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss} KiB peak RSS')
    times = collections.Counter()
    for line in p.stderr.splitlines():
        if line.startswith('{"compiler_profile"'):
            for r in json.loads(line)['records']:
                times[r['phase']] += r['self_ns']
        else:
            print(line[:240])
    if p.returncode:
        raise SystemExit(p.returncode)
    with image.open('rb') as stream:
        print(hashlib.file_digest(stream, 'sha256').hexdigest())
    print('Exclusive milliseconds', [(k, round(t/1e6)) for k, t in times.most_common(10)])
