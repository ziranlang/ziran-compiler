#!/usr/bin/env python3
"""Link the typed ZX entries directly, discarding unused managed wrappers."""
import math
from pathlib import Path
import platform
import random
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
function whole(x: number, y: number, n: number): number {
  for (let i = 0; i < n; i++) x = (x + (i & 7)) % y;
  return x;
}
whole(1, 2, 3); rem(12, 5); below(1, 2, 3); through(1, 2, 3);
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
extern double WHOLE(unsigned, void *, void *, double, double, double);
extern double THROUGH(unsigned, void *, void *, double, double, double);
#endif
static const Number cases[][7] = {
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
    if (differs(WHOLE(32, 0, 0, x, y, p[3].value), p[6])) return 4;
#endif
  }
  return 0;
}
'''


INTEGER = '''
int s32(int x, int y) { return x % y; }
unsigned u32(unsigned x, unsigned y) { return x % y; }
long long s64(long long x, long long y) { return x % y; }
unsigned long long u64(unsigned long long x, unsigned long long y) { return x % y; }
long long sd64(long long x, long long y) { return x / y; }
unsigned long long ud64(unsigned long long x, unsigned long long y) { return x / y; }
int main(void) { return sd64(43,7) + ud64(17,3) + s32(43,7) + u32(17,5) + s64(17,3) + u64(17,4); }
'''
INTEGER_ENTRY = r'''
typedef unsigned long long U;
extern int S32(unsigned, void *, void *, int, int);
extern unsigned U32(unsigned, void *, void *, unsigned, unsigned);
extern long long S64(unsigned, void *, void *, long long, long long);
extern U U64(unsigned, void *, void *, U, U);
extern long long SD64(unsigned, void *, void *, long long, long long);
extern U UD64(unsigned, void *, void *, U, U);
static const U cases[][8] = {
#include "cases.inc"
};
static __attribute__((noreturn)) void finish(int);
static volatile unsigned expected;
void zx_ir_typed_failure(void *mem, void *trace, unsigned code, unsigned line, unsigned id) {
  finish(expected && expected == code ? 0 : 7);
}
static int checks(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
    const U *p = cases[i];
    if ((unsigned)p[1]) {
      if ((unsigned)S32(32, 0, 0, p[0], p[1]) != p[2]) return 1;
      if (U32(32, 0, 0, p[0], p[1]) != p[3]) return 2;
    }
    if ((U)S64(32, 0, 0, p[0], p[1]) != p[4]) return 3;
    if (U64(32, 0, 0, p[0], p[1]) != p[5]) return 4;
    if ((U)SD64(32, 0, 0, p[0], p[1]) != p[6]) return 8;
    if (UD64(32, 0, 0, p[0], p[1]) != p[7]) return 9;
  }
  expected = TRAP == 1 ? 1 : 2;
  if (TRAP == 1) S32(32, 0, 0, 123, 0);
  else if (TRAP == 2) U64(32, 0, 0, 123, 0);
  else if (TRAP == 3) SD64(32, 0, 0, 123, 0);
  else UD64(32, 0, 0, 123, 0);
  return 6;
}
'''


def integer_cases():
    rng = random.Random(1019)
    pairs = [(x, y) for x in (0, 1, 2**31, 2**63, 2**64-1, 2**63+5)
             for y in (1, 3, 2**31, 2**32-1, 2**63, 2**64-1)]
    pairs.extend((rng.getrandbits(64), rng.randrange(1, 2**bits))
                 for bits in (8, 64) for _ in range(128))
    for x, y in pairs:
        row = [x, y]
        for bits in (32, 64):
            high = 1 << (bits - 1)
            mask = 2 * high - 1
            a, b = x & mask, y & mask
            sx, sy = (a ^ high) - high, (b ^ high) - high
            magnitude = abs(sx) % abs(sy) if b else 0
            row.extend([(-magnitude if sx < 0 else magnitude) & mask, a % b if b else 0])
        quotient = abs(sx) // abs(sy)
        row.extend([(-quotient if (sx < 0) != (sy < 0) else quotient) & mask, x // y])
        yield '{' + ', '.join('%#xULL' % n for n in row) + '},\n'


def remainder(x, y):
    return math.fmod(x, y) if math.isfinite(x) and y else math.nan


def loop(x, y, n, inclusive, whole=False):
    i = 0
    while i < n or (inclusive and i == n):
        x = remainder(x + (i & 7), y) if whole else remainder(x + 1.25, y) + i % 5
        i += 1
    return x


def single(x):
    try:
        return struct.unpack('<f', struct.pack('<f', x))[0]
    except OverflowError:
        return math.copysign(math.inf, x)


def cases(narrow):
    bounds = [7, 4.5, 0, -0.25, 3, 0.25, -math.inf, math.nan, 11.75]
    pairs = [(53, 7), (-8, 4), (2**31-1, 3), (13.25, 7), (-19.5, -3), (2**-147, 3 * 2**-149)] + remainder_pairs()
    for i, (x, y) in enumerate(pairs):
        if narrow:
            x, y = single(x), single(y)
        n = bounds[i % len(bounds)]
        values = (x, y, remainder(x, y), n, loop(x, y, n, False), loop(x, y, n, True),
                  loop(x, y, n, False, whole=True))
        bits = struct.unpack('<7Q', struct.pack('<7d', *values))
        yield '{' + ', '.join('{%#xULL}' % b for b in bits) + '},\n'


def check(work, filename, source):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    narrow = filename == 'single.c'
    integer = filename == 'integer.c'
    src = work / filename
    src.write_text(source)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    run(ZIRAN, 'emit-native', 'app.zx', '-o', 'app.ll')
    ir = (work / 'app.ll').read_text()
    assert ' = frem ' not in ir
    if integer:
        entries = {}
        pattern = r'define internal i(32|64) @zx_t(\d+)\([^\n]*\) alwaysinline \{(.*?)\n\}'
        for bits, index, body in re.findall(pattern, ir, re.S):
            # Match by the ZX source line independently of the emitted operator.
            trap = re.search(r'@zx_ir_typed_failure\(ptr %mem, ptr %trace, i32 [12], i32 (\d+),', body)
            if trap:
                line = source.splitlines()[int(trap[1]) - 1]
                name = re.search(r'\b([su]d?' + bits + r')\(', line)[1].upper()
                entries[name] = index
        assert set(entries) == {'S32', 'U32', 'S64', 'U64', 'SD64', 'UD64'}, entries
    elif narrow:
        ids, = re.findall(r'define internal float @zx_t(\d+)\([^\n]*\) alwaysinline', ir)
        entries = {'REM': ids}
    else:
        entries = {'REM': '1', 'BELOW': '2', 'THROUGH': '3', 'WHOLE': '4'}
        whole = ir.split('define internal i32 @fast_zx_4_')[1].split('\n}')[0]
        assert 'call i64 @zx_srem64(' in whole
        for index in ('2', '3'):
            fast = ir.split('define internal i32 @fast_zx_' + index + '_')[1].split('\n}')[0]
            assert 'call double @zx_remainder(' in fast
    data = list(integer_cases() if integer else cases(narrow))
    (work / 'cases.inc').write_text(''.join(data))
    (work / 'entry.c').write_text((INTEGER_ENTRY if integer else ENTRY) + START)
    for triple, emulator, names in TARGETS:
        run(ZIRAN, 'build', 'app.zx', '--target', 'asm', '--arch', names[0], '-o', 'app.s')
        listing = (work / 'app.s').read_text()
        target = '--target=' + triple
        run(CLANG, target, '-c', 'app.s', '-o', 'app.o')
        flags = ['-DREAL=' + ('float' if narrow else 'double')]
        for name, index in entries.items():
            symbol, = re.findall(r'^(zx_tu_[0-9a-f]+_' + index + '):', listing, re.M)
            flags.append(f'-D{name}={symbol}')
        runner = [] if platform.machine() in names else [emulator]
        for trap in ((1, 2, 3, 4) if integer else (0,)):
            run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
                '-Wl,--gc-sections', '-O2', *flags, f'-DTRAP={trap}', 'entry.c', 'app.o', '-o', 'check')
            run(*runner, './check')
        print(names[0], src.name, len(data), 'inputs passed')


if __name__ == '__main__':
    for filename, source in [('integer.c', INTEGER), ('typed.ts', TYPED), ('single.c', SINGLE)]:
        with tempfile.TemporaryDirectory() as folder:
            check(Path(folder), filename, source)
