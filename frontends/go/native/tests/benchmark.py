#!/usr/bin/env python3
"""Build library_speed.go with Go and Ziran and compare validated Linux runs."""
import argparse
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SDK = ROOT.parents[4]


def measure(program):
    run = subprocess.run([program], capture_output=True, text=True, check=True, timeout=90)
    timings = {}
    for line in run.stderr.splitlines():
        match = re.fullmatch(r'(\w+)\s+(\d+\.\d+) ms', line)
        if not match or match[1] in timings:
            raise ValueError(f'{program}: unexpected benchmark output {line!r}')
        timings[match[1]] = float(match[2])
    names = [line.split()[0] for line in run.stdout.splitlines()]
    if not names or names != list(timings) or min(timings.values()) <= 0:
        raise ValueError(f'{program}: missing result or timing')
    return run.stdout, timings


def compare(reference, compiled, rounds):
    samples = {}
    expected = None
    for i in range(rounds):
        pair = [reference, compiled] if i % 2 == 0 else [compiled, reference]
        for program in pair:
            results, times = measure(program)
            if expected is None:
                expected = results
            if results != expected:
                raise ValueError(f'{program}: result mismatch\n{results}expected\n{expected}')
            for name, ms in times.items():
                samples.setdefault((program, name), []).append(ms)
    print(f'Median of {rounds} runs, each best of five, in ms')
    print(f'{"Work":12} {"Go":>8} {"ZX":>8} {"ZX/Go":>8}')
    for name in times:
        go, zx = (median(samples[p, name]) for p in (reference, compiled))
        print(f'{name:12} {go:8.2f} {zx:8.2f} {zx/go:7.2f}x')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rounds', type=int, default=11)
    parser.add_argument('--ed25519', action='store_true', help='time signing, repeated-key and rotating-key verification separately')
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error('--rounds must be positive')
    with tempfile.TemporaryDirectory(prefix='go-library-') as folder:
        work = Path(folder)
        source = HERE / ('benchmarks/ed25519.go' if args.ed25519 else 'library_speed.go')
        reference, compiled = work / 'reference', work / 'compiled'
        tool, c, image = work / 'gonative', work / 'library.c', work / 'library.zx'
        for command in (['go', 'build', '-o', reference, source],
                        ['go', 'build', '-o', tool, '.'],
                        [tool, '-root', ROOT, '-o', c, source],
                        [SDK / 'ziran', 'encode', c, '-o', image],
                        [SDK / 'ziran', 'build', image, '--target', 'native', '-o', compiled]):
            subprocess.run(command, cwd=ROOT, check=True)
        compare(reference, compiled, args.rounds)


if __name__ == '__main__':
    main()
