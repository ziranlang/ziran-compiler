#!/usr/bin/env python3
"""Linux cross-export smoke test. Requires Clang, LLD and QEMU user mode."""
import os
from pathlib import Path
import platform
import subprocess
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
#if defined(__x86_64__)
// Linux enters directly, without the return address expected by the C ABI.
__attribute__((force_align_arg_pointer))
#endif
void _start(void) {
  int failed = zx_image_size != IMAGE_SIZE || zx_body_count != 6 || zx_bodies[0] ||
               check(1, 42.0) || check(2, 1.0) || check(3, -1.5) ||
               check(4, -0.0) || check(5, 3.0);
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
'''


def main():
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)

        def run(*args):
            subprocess.run(args, cwd=work, check=True)

        # Finite constant remainders must link without libm or ARM division helpers.
        (work / 'answer.js').write_text('''
function answer() { return 42; }
function whole() { return 43 % 7; }
function fractional() { return -9.5 % 4; }
function signedZero() { return -8 % 4; }
function nested() { return (4294967299 % 16) % 7; }
answer(); whole(); fractional(); signedZero(); nested();
''')
        (work / 'entry.c').write_text(ENTRY)
        run(ZIRAN, 'build', 'answer.js', '--target', 'zx', '-o', 'answer.zx')
        (work / 'answer.js').unlink()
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
