#!/usr/bin/env python3
"""Call saved ZX rounding functions through separately linked C data, without libm."""
import json
import math
from pathlib import Path
import platform
import random
import re
import struct
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN
from test_assembly_remainders import single

SOURCE = '''
#include <math.h>
double down(double x) { return floor(x); }
double up(double x) { return ceil(x); }
double cut(double x) { return trunc(x); }
float downf(float x) { return floorf(x); }
float upf(float x) { return ceilf(x); }
float cutf(float x) { return truncf(x); }
int main(void) { return down(2)+up(3)+cut(4)+downf(5)+upf(6)+cutf(7); }
'''
TYPES = '''
typedef double Wide(unsigned, void *, void *, double);
typedef float Narrow(unsigned, void *, void *, float);
'''
TABLE = '''
extern Wide DOWN, UP, CUT;
extern Narrow DOWNF, UPF, CUTF;
Wide *const wide[] = {DOWN, UP, CUT};
Narrow *const narrow[] = {DOWNF, UPF, CUTF};
'''
ENTRY = '''
extern Wide *const wide[];
extern Narrow *const narrow[];
typedef union { unsigned long long bits; double value; } Real;
static const Real cases[][8] = {
#include "cases.inc"
};
static int differs(double actual, Real want) {
  Real got = {.value = actual};
  return __builtin_isnan(want.value) ? !__builtin_isnan(actual) : got.bits != want.bits;
}
static int checks(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
    const Real *p = cases[i];
    for (unsigned j = 0; j < 3; ++j) {
      if (differs(wide[j](32, 0, 0, p[0].value), p[1+j])) return 1+j;
      if (differs(narrow[j](32, 0, 0, p[4].value), p[5+j])) return 4+j;
    }
  }
  return 0;
}
'''


def rounded(x):
    if not math.isfinite(x):
        return [x] * 4
    return [x] + [math.copysign(op(x), x) for op in (math.floor, math.ceil, math.trunc)]


def cases():
    rng = random.Random(1125)
    values = [0., math.ulp(0.), 2.**-149, 0.5, 1.5, math.inf, math.nan]
    for exponent in range(54):
        x = 2.**exponent
        values.extend((math.nextafter(x, 0.), x, math.nextafter(x, math.inf),
                       x - 2.**(exponent-24), x + 2.**(exponent-23)))
    values.extend(math.ldexp(rng.random(), rng.randrange(-150, 54)) for _ in range(128))
    for v in values:
        for x in (v, -v):
            bits = struct.unpack('<8Q', struct.pack('<8d', *rounded(x), *rounded(single(x))))
            yield '{' + ', '.join('{%#xULL}' % b for b in bits) + '},\n'


def check(work):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / 'round.c'
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    info = json.loads(subprocess.check_output([ZIRAN, 'inspect', 'app.zx', '--details'], cwd=work))
    rows = list(cases())
    (work / 'cases.inc').write_text(''.join(rows))
    (work / 'table.c').write_text(TYPES + TABLE)
    (work / 'entry.c').write_text(TYPES + ENTRY + START)
    for triple, emulator, names in TARGETS:
        run(ZIRAN, 'build', 'app.zx', '--target', 'asm', '--arch', names[0], '-o', 'app.s')
        listing = (work / 'app.s').read_text()
        flags = []
        for name in ('down', 'up', 'cut', 'downf', 'upf', 'cutf'):
            _, body = [i for i, f in enumerate(info['functionTable']) if f['name'] == name]
            symbol, = re.findall(rf'^(zx_tu_[0-9a-f]+_{body}):', listing, re.M)
            flags.append(f'-D{name.upper()}={symbol}')
        target = '--target=' + triple
        run(CLANG, target, '-c', 'app.s', '-o', 'app.o')
        run(CLANG, target, '-ffreestanding', *flags, '-c', 'table.c', '-o', 'table.o')
        run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
            '-Wl,--gc-sections', '-O2', 'entry.c', 'table.o', 'app.o', '-o', 'check')
        runner = [] if platform.machine() in names else [emulator]
        run(*runner, './check')
        print(names[0], 6 * len(rows), 'indirect rounding calls passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
