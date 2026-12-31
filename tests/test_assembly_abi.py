#!/usr/bin/env python3
"""Call saved ZX typed bodies from separately compiled, freestanding C."""
import math
import platform
from pathlib import Path
import random
import re
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN

# Ten doubles and six integers exhaust both ARM argument register banks.
SOURCE = '''
double mix(int a, double b, long long c, double d, unsigned e, double f,
           unsigned long long g, double h, int i, double j, int k, double l,
           double m, double n, double o, double p) {
  return a - b + (double)c + d - e + f + (double)g - h + i + j - k + l - m + n - o + p;
}
unsigned long long bits(unsigned long long x, int i, long long y, int j, unsigned k) {
  return (x << i) ^ (y >> j) ^ (x >> k);
}
float narrow(long long x) { return (float)x; }
float positive(unsigned low, unsigned high) {
  return (float)(((unsigned long long)high << 32) | low);
}
int s32(double x) { return (int)x; }
unsigned u32(double x) { return (unsigned)x; }
long long s64(double x) { return (long long)x; }
unsigned long long u64(double x) { return (unsigned long long)x; }
int main(void) {
  return (int)mix(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16) + bits(1,2,3,4,5)
         + (int)narrow(-1) + (int)positive(1,0) + s32(1) + u32(2) + s64(3) + u64(4);
}
'''
ENTRY = '''
typedef unsigned long long U;
typedef long long S;
extern double MIX(unsigned, void *, void *, int, double, S, double, unsigned, double,
                  U, double, int, double, int, double, double, double, double, double);
extern U BITS(unsigned, void *, void *, U, int, S, int, unsigned);
static const struct { U x, y; int i, j; unsigned k; U bits; double mixed; } cases[] = {
#include "cases.inc"
};
extern float NARROW(unsigned, void *, void *, S);
extern float POSITIVE(unsigned, void *, void *, unsigned, unsigned);
static const struct { U bits; double signed_value, unsigned_value; } floats[] = {
#include "floats.inc"
};
extern int S32(unsigned, void *, void *, double);
extern unsigned U32(unsigned, void *, void *, double);
extern S S64(unsigned, void *, void *, double);
extern U U64(unsigned, void *, void *, double);
static __attribute__((noreturn)) void finish(int);
static volatile unsigned expected;
void zx_ir_typed_failure(void *mem, void *trace, unsigned code, unsigned line, unsigned id) {
  finish(expected && expected == line && code == 4 ? 0 : 8);
}
static int checks(void) {
  for (unsigned t = 0; t < sizeof cases / sizeof *cases; ++t) {
    U x = cases[t].x;
    S y = cases[t].y;
    if (BITS(32, 0, 0, x, cases[t].i, y, cases[t].j, cases[t].k) != cases[t].bits) return 1;
    if (MIX(32, 0, 0, -17, 0.5, y, 3.25, 0x80000001u, 4.75, x, 6.5, -19, 1.25,
            22, 8.125, 31.5, 0.25, 16.75, 61.375) != cases[t].mixed) return 2;
  }
  for (unsigned t = 0; t < sizeof floats / sizeof *floats; ++t) {
    U x = floats[t].bits;
    if (NARROW(32, 0, 0, x) != floats[t].signed_value) return 9;
    if (POSITIVE(32, 0, 0, x, x >> 32) != floats[t].unsigned_value) return 10;
  }
#include "convert.inc"
  expected = LINE;
  INVALID(32, 0, 0, INPUT);
  return 7;
}
'''


def vectors():
    rng = random.Random(1031)
    mask = 2**64 - 1
    counts = [0, 1, 31, 32, 33, 63, 64, 65, 127, -1]
    edges = [0, 1, 2**32-1, 2**53+1, 2**53+3, 2**63-1, 2**63, mask]
    pairs = [(x, y) for x in edges for y in edges]
    pairs += [(rng.getrandbits(64), rng.getrandbits(64)) for _ in range(128)]
    for t, (x, raw) in enumerate(pairs):
        y = raw if raw < 2**63 else raw - 2**64
        i, j, k = (counts[(t + n) % len(counts)] for n in (0, 3, 7))
        bits = ((x << (i & 63)) ^ (y >> (j & 63)) ^ (x >> (k & 63))) & mask
        mixed = (-17 - 0.5 + float(y) + 3.25 - 0x80000001 + 4.75 + float(x) - 6.5
                 - 19 + 1.25 - 22 + 8.125 - 31.5 + 0.25 - 16.75 + 61.375)
        yield f'{{{x}ULL, {raw}ULL, {i}, {j}, {k & 0xffffffff}u, {bits}ULL, {mixed.hex()}}},\n'


def binary32(x):
    # Round the integer directly to 24 significant bits, ties to even.
    unit = 1 << max(0, abs(x).bit_length() - 24)
    mantissa, tail = divmod(abs(x), unit)
    if 2 * tail > unit or (2 * tail == unit and mantissa & 1):
        mantissa += 1
    return float((-1 if x < 0 else 1) * mantissa * unit).hex()


def float_cases():
    mask = 2**64 - 1
    values = {0, 1, mask, 2**63, 2**63-1}
    for exponent in range(24, 64):
        for odd in (1, 3):
            midpoint = (1 << exponent) + (odd << (exponent - 24))
            for delta in (-1, 0, 1):
                x = midpoint + delta
                values.update((x, -x & mask))
    for x in sorted(values):
        signed = x if x < 2**63 else x - 2**64
        yield f'{{{x}ULL, {binary32(signed)}, {binary32(x)}}},\n'


def conversions():
    rng = random.Random(1032)
    for status, name in enumerate(('s32', 'u32', 's64', 'u64'), 3):
        width = int(name[1:])
        high = 1 << (width - int(name[0] == 's'))
        low = -high if name[0] == 's' else 0
        values = [float(low), math.nextafter(low, math.inf), math.nextafter(high, 0),
                  -0.999, -0.0, 0.125, 1.999, 2**31 - 0.5, float.fromhex('0x1p-1074')]
        if width == 32:
            values.append(math.nextafter(low - 1, math.inf))
        else:
            values.extend([2**32 - 0.25, 2**32 + 0.75, float(2**53 + 2)])
        values.extend(rng.uniform(low, high) for _ in range(64))
        for x in values:
            result = int(x) & (2**64 - 1)
            yield f'  if ((U){name.upper()}(32, 0, 0, {x.hex()}) != {result}ULL) return {status};\n'


def check(work):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / 'mix.c'
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    run(ZIRAN, 'emit-native', 'app.zx', '-o', 'app.ll')
    ir = (work / 'app.ll').read_text()
    entries = {}
    for name, result, last in [('MIX', 'double', 15), ('BITS', 'i64', 4),
                               ('NARROW', 'float', 0), ('POSITIVE', 'float', 1)]:
        entries[name], = re.findall(rf'define internal {result} @zx_t(\d+)\(.* %a{last}\)', ir)
    lines = {}
    for line, index in re.findall(r'@zx_ir_typed_failure\(ptr %mem, ptr %trace, i32 4, i32 (\d+), i32 (\d+)\)', ir):
        text = SOURCE.splitlines()[int(line) - 1]
        match = re.search(r'\b([su](?:32|64))\(double x\)', text)
        if match:
            name = match[1].upper()
            entries[name] = index
            lines[name] = line
    floats = list(float_cases())
    (work / 'floats.inc').write_text(''.join(floats))
    casts = list(conversions())
    (work / 'convert.inc').write_text(''.join(casts))
    data = list(vectors())
    (work / 'cases.inc').write_text(''.join(data))
    (work / 'entry.c').write_text(ENTRY + START)
    for triple, emulator, names in TARGETS:
        run(ZIRAN, 'build', 'app.zx', '--target', 'asm', '--arch', names[0], '-o', 'app.s')
        listing = (work / 'app.s').read_text()
        target = '--target=' + triple
        run(CLANG, target, '-c', 'app.s', '-o', 'app.o')
        flags = []
        for name, index in entries.items():
            symbol, = re.findall(r'^(zx_tu_[0-9a-f]+_' + index + '):', listing, re.M)
            flags.append(f'-D{name}={symbol}')
        runner = [] if platform.machine() in names else [emulator]
        invalid = [('S32', '-2147483649.0'), ('U32', '-1.0'), ('S64', '-0x1.0000000000001p63'),
                   ('U64', '0x1p64'), ('S64', '__builtin_nan("")'), ('U32', '__builtin_inf()')]
        for name, value in invalid:
            run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
                '-Wl,--gc-sections', '-O2', *flags, '-DINVALID=' + name, '-DINPUT=' + value,
                '-DLINE=' + lines[name], 'entry.c', 'app.o', '-o', 'check')
            run(*runner, './check')
        print(names[0], len(data), 'ABI inputs,', len(casts) + 2 * len(floats), 'casts,', len(invalid), 'traps passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
