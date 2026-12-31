#!/usr/bin/env python3
"""Check aggregate returns and portable pointer offsets against a C caller."""
from pathlib import Path
import platform
import re
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN

SOURCE = '''
typedef struct { unsigned words[48]; } Packet;
Packet packet(unsigned i, unsigned value) {
  Packet result = {0};
  result.words[i] = value;
  return result;
}
unsigned touch(Packet *base, int n, int i, unsigned delta) {
  return base[n].words[i] += delta;
}
int indexof(Packet *base, Packet *p) { return p - base; }
int main(void) {
  Packet a = packet(5, 1);
  return touch(&a, 0, 5, 3) + indexof(&a, &a);
}
'''
ENTRY = '''
typedef struct { unsigned char *base; unsigned top, limit; } Memory;
extern unsigned PACKET(unsigned, Memory *, void *, unsigned, unsigned, unsigned);
extern unsigned TOUCH(unsigned, Memory *, void *, unsigned, int, int, unsigned);
extern int INDEXOF(unsigned, Memory *, void *, unsigned, unsigned);
static __attribute__((noreturn)) void finish(int);
// The caller provides a live stack. Any allocation request is an error.
unsigned zx_ir_memory(Memory *m, unsigned op, unsigned a, unsigned b, unsigned c) {
  finish(9);
}
static unsigned char bytes[4096];
static int checks(void) {
  Memory m = {bytes, sizeof bytes, 2048};
  for (unsigned i = 0; i < 48; ++i) {
    unsigned dest = 513 + (i & 3), word = 0x803040ffu + i;
    for (unsigned j = 0; j < sizeof bytes; ++j) ((volatile unsigned char *)bytes)[j] = 0xa5;
    if (PACKET(32, &m, 0, dest, i, word) != dest || m.top != sizeof bytes) return 1;
    int n = (int)(i % 5) - 2;
    unsigned base = dest - n * 192;
    if (INDEXOF(32, &m, 0, base, dest) != n) return 2;
    if (TOUCH(32, &m, 0, base, n, i, 0x80000003u) != word + 0x80000003u) return 3;
    word += 0x80000003u;
    for (unsigned j = 0; j < sizeof bytes - 192; ++j) {
      unsigned offset = j - dest;
      unsigned expected = offset >= 192 ? 0xa5 : offset / 4 == i ?
                          (word >> (8 * (offset & 3))) & 255 : 0;
      if (bytes[j] != expected) return 4;
    }
  }
  return 0;
}
'''


def check(work):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / 'memory.c'
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    run(ZIRAN, 'emit-native', 'app.zx', '-o', 'app.ll')
    ir = (work / 'app.ll').read_text()
    entries = {}
    for name, last in [('PACKET', 2), ('TOUCH', 3), ('INDEXOF', 1)]:
        entries[name], = re.findall(rf'define internal i32 @zx_t(\d+)\(.* %a{last}\)', ir)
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
        run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
            '-Wl,--gc-sections', '-O2', *flags, 'entry.c', 'app.o', '-o', 'check')
        runner = [] if platform.machine() in names else [emulator]
        run(*runner, './check')
        print(names[0], '48 aggregate returns and indexed writes passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
