#!/usr/bin/env python3
"""Link the typed ZX entries directly, discarding unused managed wrappers."""
import math
from pathlib import Path
import platform
import re
import struct
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN, remainder_pairs

TYPED = '''
function rem(x: number, y: number): number { return x % y; }
function below(x: number, y: number, n: number): number {
  for (let i = 0; i < n; i++) x = (x + 1.25) % y + (i % 5);
  return x;
}
function through(x: number, y: number, n: number): number {
  for (let i = 0; i <= n; i++) x = (x + 1.25) % y + (i % 5);
  return x;
}
rem(12, 5); below(1, 2, 3); through(1, 2, 3);
'''
# The Ziran C frontend accepts floating % and emits a binary32 FREM directly.
SINGLE = '''
float remf(float x, float y) { return x % y; }
int main(void) { return (int)remf(13, 2); }
'''
ENTRY = r'''
typedef union { unsigned long long bits; double value; } Number;
extern REAL REM(unsigned, void *, void *, REAL, REAL);
#ifdef BELOW
extern double BELOW(unsigned, void *, void *, double, double, double);
extern double THROUGH(unsigned, void *, void *, double, double, double);
#endif
static const Number cases[][6] = {
#include "cases.inc"
};
static int differs(double actual, Number expected) {
  Number result = {.value = actual};
  return __builtin_isnan(expected.value) ? !__builtin_isnan(actual) : result.bits != expected.bits;
}
static int checks(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
    const Number *p = cases[i];
    double x = p[0].value, y = p[1].value;
    if (differs(REM(32, 0, 0, x, y), p[2])) return 1;
#ifdef BELOW
    if (differs(BELOW(32, 0, 0, x, y, p[3].value), p[4])) return 2;
    if (differs(THROUGH(32, 0, 0, x, y, p[3].value), p[5])) return 3;
#endif
  }
  return 0;
}
'''


def remainder(x, y):
    return math.fmod(x, y) if math.isfinite(x) and y else math.nan


def loop(x, y, n, inclusive):
    i = 0
    while i < n or (inclusive and i == n):
        x = remainder(x + 1.25, y) + i % 5
        i += 1
    return x


def single(x):
    try:
        return struct.unpack('<f', struct.pack('<f', x))[0]
    except OverflowError:
        return math.copysign(math.inf, x)


def cases(narrow):
    bounds = [7, 4.5, 0, -0.25, 3, 0.25, -math.inf, math.nan, 11.75]
    pairs = [(13.25, 7), (-19.5, -3), (2**-147, 3 * 2**-149)] + remainder_pairs()
    for i, (x, y) in enumerate(pairs):
        if narrow:
            x, y = single(x), single(y)
        n = bounds[i % len(bounds)]
        values = (x, y, remainder(x, y), n, loop(x, y, n, False), loop(x, y, n, True))
        bits = struct.unpack('<6Q', struct.pack('<6d', *values))
        yield '{' + ', '.join('{%#xULL}' % b for b in bits) + '},\n'


def check(work, narrow):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / ('single.c' if narrow else 'typed.ts')
    src.write_text(SINGLE if narrow else TYPED)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    run(ZIRAN, 'emit-native', 'app.zx', '-o', 'app.ll')
    ir = (work / 'app.ll').read_text()
    assert ' = frem ' not in ir
    if narrow:
        ids, = re.findall(r'define internal float @zx_t(\d+)\([^\n]*\) alwaysinline', ir)
        entries = {'REM': ids}
    else:
        entries = {'REM': '1', 'BELOW': '2', 'THROUGH': '3'}
        for index in ('2', '3'):
            fast = ir.split('define internal i32 @fast_zx_' + index + '_')[1].split('\n}')[0]
            assert 'call double @zx_remainder(' in fast
    data = list(cases(narrow))
    (work / 'cases.inc').write_text(''.join(data))
    (work / 'entry.c').write_text(ENTRY + START)
    for triple, emulator, names in TARGETS:
        run(ZIRAN, 'build', 'app.zx', '--target', 'asm', '--arch', names[0], '-o', 'app.s')
        listing = (work / 'app.s').read_text()
        target = '--target=' + triple
        run(CLANG, target, '-c', 'app.s', '-o', 'app.o')
        flags = ['-DREAL=' + ('float' if narrow else 'double')]
        for name, index in entries.items():
            symbol, = re.findall(r'^(zx_tu_[0-9a-f]+_' + index + '):', listing, re.M)
            flags.append(f'-D{name}={symbol}')
        run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
            '-Wl,--gc-sections', '-O2', *flags, 'entry.c', 'app.o', '-o', 'check')
        runner = [] if platform.machine() in names else [emulator]
        run(*runner, './check')
        print(names[0], src.name, len(data), 'inputs passed')


if __name__ == '__main__':
    for narrow in (False, True):
        with tempfile.TemporaryDirectory() as folder:
            check(Path(folder), narrow)
