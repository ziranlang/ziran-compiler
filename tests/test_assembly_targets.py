#!/usr/bin/env python3
"""Linux cross-export smoke test. Requires Clang, LLD and QEMU user mode."""
import math
import os
from pathlib import Path
import platform
import random
import struct
import subprocess
import sys
import tempfile

ZIRAN = Path(__file__).resolve().parents[3] / 'ziran'
CLANG = os.environ.get('ZIRAN_CLANG', 'clang')
TARGETS = (
    ('armv7-linux-gnueabihf', 'qemu-arm', ('arm32', 'arm', 'armv7', 'armv7l', 'armhf')),
    ('armv7-linux-gnueabihf', 'qemu-arm', ('thumb2', 'thumb-2', 'thumbv7')),
    ('aarch64-linux-gnu', 'qemu-aarch64', ('aarch64', 'arm64')),
    ('x86_64-linux-gnu', 'qemu-x86_64', ('x86_64', 'x86-64', 'amd64')),
)

# Call the emitted leaves through the public body table without a target libc.
# The module initializer is interpreted, so its entry must still be null.
ENTRY = r'''
typedef struct { unsigned tag; double number; } Value;
typedef unsigned (*Body)(void *, Value *, Value *, Value *, unsigned);
extern Body const zx_bodies[];
extern const unsigned zx_body_count;
extern const unsigned long long zx_image_size;
static Value regs[16];
static int check(unsigned index, double expected) {
  if (!zx_bodies[index]) return 1;
  unsigned slot = zx_bodies[index](0, regs, 0, 0, 0);
  return (index == 1 && slot != 0) || slot >= 16 || regs[slot].tag != 1 || regs[slot].number != expected ||
         __builtin_signbit(regs[slot].number) != __builtin_signbit(expected);
}
// Nonnumeric arguments need runtime dispatch. Fail on any such call here.
void zx_op_ARITH(void *ctx, const unsigned *ops, unsigned count) {
  __builtin_trap();
}
typedef union { unsigned long long bits; double value; } Binary64;
static const Binary64 cases[][5] = {
#include "cases.inc"
};
static int dynamic_remainders(void) {
  if (!zx_bodies[6] || !zx_bodies[7] || !zx_bodies[8]) return 1;
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
    Value args[] = {{1, cases[i][0].value}, {1, cases[i][1].value}};
    for (unsigned k = 0; k < 3; k++) {
      unsigned slot = zx_bodies[6 + k](0, regs, args, 0, 2);
      if (slot >= 16 || regs[slot].tag != 1) return 1;
      Binary64 result = {.value = regs[slot].number};
      Binary64 expected = cases[i][2 + k];
      if (__builtin_isnan(expected.value) ? !__builtin_isnan(result.value)
                                         : result.bits != expected.bits) return 1;
    }
  }
  return 0;
}
static int checks(void) {
  return zx_image_size != IMAGE_SIZE || zx_body_count != 9 || zx_bodies[0] ||
         check(1, 42.0) || check(2, 1.0) || check(3, -1.5) ||
         check(4, -0.0) || check(5, 3.0) || dynamic_remainders();
}
'''

START = r'''
static __attribute__((noreturn)) void finish(int failed) {
#if defined(__arm__)
  register int status asm("r0") = failed;
  register int number asm("r7") = 1;
  asm volatile("svc 0" : : "r"(status), "r"(number));
#elif defined(__aarch64__)
  register int status asm("w0") = failed;
  register int number asm("w8") = 93;
  asm volatile("svc 0" : : "r"(status), "r"(number));
#elif defined(__x86_64__)
  asm volatile("syscall" : : "a"(60), "D"(failed) : "rcx", "r11");
#endif
  __builtin_unreachable();
}
#if defined(__x86_64__)
// Linux enters directly, without the return address expected by the C ABI.
__attribute__((force_align_arg_pointer))
#endif
void _start(void) { finish(checks()); }
'''


def remainder_pairs():
    # Inputs and expected bits are linked separately from the saved ZX image.
    tiny = math.ulp(0.0)
    big = sys.float_info.max
    pairs = [(43, 7), (2**32 - 1, 65537), (2**32 - 1, 65536), (2**32, 3),
             (1, 3), (-8, 4), (8, -4), (-0.0, 3), (0, -1), (1, 0), (1, -0.0),
             (-9.5, 4), (5, -2.25), (big, big), (big, big / 2), (big, tiny * 3),
             (tiny * 7, tiny * 3), (-tiny, tiny), (1, math.inf), (math.inf, 2),
             (math.nan, 1), (1, math.nan), (1, 0.1), (2, math.nextafter(1, 2))]
    for exponent in (31, 32, 33, 51, 52, 53, 62, 63, 64, 82, 83, 84):
        x = 2.0 ** exponent
        pairs.extend([(math.nextafter(x, 0), big), (-math.nextafter(x, big), big)])
    rng = random.Random(1013)
    for _ in range(96):
        pairs.append((rng.randrange(2**32), rng.randrange(1, 2**30)))
        pairs.append(struct.unpack('<dd', rng.randbytes(16)))
    return pairs


def remainder_cases():
    for x, y in remainder_pairs():
        expected = math.fmod(x, y) if math.isfinite(x) and y else math.nan
        word = int(expected) & 0xffffffff if math.isfinite(expected) else 0
        left = int(x) & 0xffffffff if math.isfinite(x) else 0
        shift = int(y) & 31 if math.isfinite(y) else 0
        bits = struct.unpack('<5Q', struct.pack('<5d', x, y, expected, word, left >> shift))
        yield '{' + ', '.join('{%#xULL}' % b for b in bits) + '},\n'


def main():
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)

        def run(*args):
            subprocess.run(args, cwd=work, check=True, timeout=30)

        # Finite constant remainders must link without libm or ARM division helpers.
        (work / 'answer.js').write_text('''
function answer() { return 42; }
function whole() { return 43 % 7; }
function fractional() { return -9.5 % 4; }
function signedZero() { return -8 % 4; }
function nested() { return (4294967299 % 16) % 7; }
function remainder(x, y) { return x % y; }
function remainderWord(x, y) { return (x % y) >>> 0; }
function shiftWord(x, y) { return x >>> y; }
answer(); whole(); fractional(); signedZero(); nested(); remainder(12, 5);
remainderWord(12, 5); shiftWord(12, 5);
''')
        (work / 'entry.c').write_text(ENTRY + START)
        run(ZIRAN, 'build', 'answer.js', '--target', 'zx', '-o', 'answer.zx')
        (work / 'answer.js').unlink()
        (work / 'cases.inc').write_text(''.join(remainder_cases()))
        size = (work / 'answer.zx').stat().st_size
        build = [ZIRAN, 'build', 'answer.zx', '--target', 'asm', '-o', 'answer.s']
        run(*build)
        run(CLANG, '-c', 'answer.s', '-o', 'host.o')
        for triple, emulator, names in TARGETS:
            target = '--target=' + triple
            run(*build, '--arch', names[0])
            listing = (work / 'answer.s').read_bytes()
            if names[0] in ('arm32', 'thumb2'):
                assert (b'.thumb_func' in listing) == (names[0] == 'thumb2')
            run(CLANG, target, '-c', 'answer.s', '-o', 'answer.o')
            run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
                '-O2', f'-DIMAGE_SIZE={size}', 'entry.c', 'answer.o', '-o', 'answer')
            runner = [] if platform.machine() in names else [emulator]
            run(*runner, './answer')
            for alias in names[1:]:
                run(*build, '--arch=' + alias)
                assert (work / 'answer.s').read_bytes() == listing, alias

        # Soft arithmetic needs the GNU EABI runtime, unlike the freestanding
        # probes above. Check the lowering before any runtime is linked.
        for arch, aliases in [('armel', ('arm32-soft', 'armv7-soft')),
                              ('thumb2-soft', ('thumbv7-soft',))]:
            run(*build, '--arch', arch)
            listing = (work / 'answer.s').read_bytes()
            assert (b'.thumb_func' in listing) == (arch == 'thumb2-soft')
            assert b'__aeabi_d' in listing and b'.fpu\tvfp' not in listing
            run(CLANG, '--target=armv7-linux-gnueabi', '-mfloat-abi=soft',
                '-c', 'answer.s', '-o', 'answer.o')
            attrs = subprocess.check_output(['readelf', '-A', work / 'answer.o'])
            assert b'Tag_ABI_VFP_args' not in attrs and b'Tag_FP_arch' not in attrs, attrs
            for alias in aliases:
                run(*build, '--arch=' + alias)
                assert (work / 'answer.s').read_bytes() == listing, alias

        for options, diagnostic in (
            (['--target', 'asm', '--arch'], '--arch requires'),
            (['--target', 'asm', '--arch='], '--arch requires'),
            (['--target', 'asm', '--arch', '--arch=thumb2'], '--arch requires'),
            (['--target', 'asm', '--arch=thumb2', '--arch=arm32'], 'only once'),
            (['--target', 'asm', '--arch=thumb1'], 'unsupported --arch thumb1'),
            (['--target', 'asm', '--arch', 'mips'], 'unsupported --arch mips'),
            (['--target', 'asm', '--arch', 'arm', '--arch=amd64'], 'only once'),
            (['--target', 'native', '--arch', 'arm64'], '--arch requires build'),
        ):
            result = subprocess.run(build[:3] + options, cwd=work, capture_output=True, text=True)
            assert result.returncode and diagnostic in result.stderr, result


if __name__ == '__main__':
    main()
