#!/usr/bin/env python3
"""Measure peak RSS of a Java build with many short names and numeric literals.

Run on Linux with the path to a freshly built ziran-compile. On Omega, packing
source text reduced peak RSS from 494416 to 472368 KiB with identical ZX bytes.
"""

import hashlib
from pathlib import Path
import resource
import subprocess
import sys
import tempfile


def workload(out):
    print('public class Workload {', file=out)
    for i in range(300):
        print(f'static int part{i}(int value) {{', file=out)
        for j in range(100):
            print(f'value = (value * 31 + {j}) ^ (value >>> 3);', file=out)
        print('return value;}', file=out)
    print('public static void main(String[] args){int value=1;', file=out)
    for i in range(300):
        print(f'value=part{i}(value);', file=out)
    print('System.out.println(value);}}', file=out)


if __name__ == '__main__':
    compiler, = sys.argv[1:]
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / 'Workload.java'
        with source.open('w') as out:
            workload(out)
        image = source.with_suffix('.zx')
        subprocess.run([compiler, 'build', source, '-o', image], check=True)
        peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
        print(f'{peak} KiB peak RSS, SHA256 {hashlib.sha256(image.read_bytes()).hexdigest()}')
