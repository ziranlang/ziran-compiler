"""Check two-way C linkage across edits and prove the library parser stayed idle."""
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[3]
HEADER = '''typedef struct { int x, y; } Pair;
extern int seed, bias;
struct State;
extern struct State *state;
Pair adjust(Pair);
int extra(int);
int increment(int);
int callback(int);
'''
LIBRARY = '''#include "shared.h"
struct State { int value; };
struct State *state;
int seed = 6;
int increment(int n) { return n + 1; }
int extra(int n) { return n + 9; }
int (*hook)(int) = callback;
Pair adjust(Pair p) {
  p.x = callback(increment(p.x) + seed);
  p.y = hook(p.y) + bias;
  return p;
}
'''
PROGRAM = '''#include "shared.h"
#include <stdio.h>
int bias = 3;
int callback(int x) { return x * 2; }
int main(void) {
  if (state) return 1;
  Pair p = {1, 4};
  p = adjust(p);
  printf("%d %d\\n", p.x, p.y);
  return 0;
}
'''


def check(folder, sources):
    program, library, header, part, image = [folder / name for name in
        ('program.c', 'library.c', 'shared.h', 'library.zlib', 'app.zx')]
    if sources:
        program, library = map(Path, sources)
    else:
        header.write_text(HEADER)
        library.write_text(LIBRARY)
        program.write_text(PROGRAM)

    samples = []

    def build(mode=None, error=None):
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_COMPILER_PROFILE='1')
        for key in ('READ', 'WRITE'):
            env.pop('ZIRAN_C_PART_' + key, None)
        if mode:
            env['ZIRAN_C_PART_' + mode] = str(part)
        start = time.monotonic()
        result = subprocess.run([ROOT / 'build/ziran-compile', 'build', program,
                                 library, '-o', image], env=env, text=True, capture_output=True)
        elapsed = 1000 * (time.monotonic() - start)
        if sources and mode != 'READ':
            print(mode or 'fresh', round(elapsed), 'ms', flush=True)
        if error:
            assert result.returncode and error in result.stderr, result.stderr[:500]
            return
        assert not result.returncode, result.stderr[:500]
        profile = next(json.loads(line) for line in result.stderr.splitlines()
                       if line.startswith('{"compiler_profile":'))
        assert not profile['incomplete']
        counts = {r['phase']: r['count'] for r in profile['records']}
        assert counts['c99.modules.parsed'] == (1 if mode == 'READ' else 2)
        assert counts.get('library.records.read', 0) == int(mode == 'READ')
        if mode == 'WRITE':
            data = part.read_bytes()
            assert data[-65:] == hashlib.sha256(data[:-65]).hexdigest().encode() + b'\0'
            assert hashlib.sha256(library.read_bytes()).hexdigest().encode() == data[8:72]
        if mode == 'READ':
            assert counts['library.frames.restored'] > 0
            phases = {r['phase']: r['self_ns'] / 1e6 for r in profile['records']}
            samples.append((elapsed, phases['library.digest'], phases['library.read']))
        return image.read_bytes()

    def execute(expected):
        result = subprocess.run([ROOT / 'build/ziran-run', image], capture_output=True)
        assert result.returncode == 0 and result.stdout == expected, result

    if sources:
        initial = build('WRITE')
        assert build() == initial
        for _ in range(5):
            assert build('READ') == initial
        print('Median of 5 reads, ms (total, part digest, declarations including source hash)',
              *(round(statistics.median(values), 2) for values in zip(*samples)))
        subprocess.run([ROOT / 'build/ziran-run', image], check=True)
        return
    initial = build('WRITE')
    execute(b'16 11\n')
    assert build('READ') == initial
    edited = PROGRAM.replace('int callback', 'int triple(int x) { return 3*x; }\nint callback').replace('x * 2', 'x * 3')
    program.write_text(edited)
    fresh = build()
    assert build('READ') == fresh
    execute(b'24 15\n')
    # Change the set of reachable library functions and renumber local calls.
    program.write_text(edited.replace('p = adjust(p);', 'p.x = extra(p.x); p = adjust(p);'))
    assert build() == build('READ')
    execute(b'51 15\n')
    program.write_text(edited.replace('x * 3', 'triple(x)'))
    build('READ', 'changed C part calling convention')
    program.write_text(PROGRAM.replace('#include "shared.h"', HEADER.replace('int x, y', 'long x, y')))
    build('READ', 'incompatible C part declaration')
    program.write_text(PROGRAM)
    header.write_text(HEADER + '\n')
    build('READ', 'changed C part header')
    header.write_text(HEADER)
    library.write_text(LIBRARY + '\n')
    build('READ', 'different library identity')
    library.write_text(LIBRARY)
    data = bytearray(part.read_bytes())
    data[len(data) // 2] ^= 1
    part.write_bytes(data)
    build('READ', 'damaged library record')
    data[len(data) // 2] ^= 1
    part.write_bytes(data[:-1])
    build('READ', 'damaged library record')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(Path(directory), sys.argv[1:])
