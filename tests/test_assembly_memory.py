#!/usr/bin/env python3
"""Check aggregate returns and portable pointer offsets against a C caller."""
import json
from pathlib import Path
import platform
import random
import re
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN

SIZES = (3, 13, 15, 17, 23, 31, 32, 33, 63, 65, 127, 129, 255, 256)
PACKED = '''
typedef struct { unsigned char data[SIZE]; } BlockSIZE;
BlockSIZE makeSIZE(unsigned i, unsigned x) {
  BlockSIZE p = {0};
  p.data[i] = x;
  return p;
}
'''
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
unsigned row(unsigned char *p, unsigned char *base, int width, int sign, unsigned bias) {
  int distance = p - base;
  if (sign) return distance / width + bias;
  return (unsigned)distance / (unsigned)width + bias;
}
int main(void) {
  Packet a = packet(5, 1);
  return BLOCKS + touch(&a, 0, 5, 3) + indexof(&a, &a)
         + row((unsigned char *)&a, (unsigned char *)&a, 7, 1, 2);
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
extern unsigned ROW(unsigned, Memory *, void *, unsigned, unsigned, int, int, unsigned);
static volatile unsigned trap;
void zx_ir_typed_failure(Memory *m, void *trace, unsigned code, unsigned line, unsigned id) {
  finish(trap && code == 1 ? 0 : 7);
}
static const unsigned rows[][4] = {
#include "rows.inc"
};
typedef unsigned (*Make)(unsigned, Memory *, void *, unsigned, unsigned, unsigned);
#include "blocks.inc"
static unsigned char bytes[4096];
static int checks(void) {
  Memory m = {bytes, sizeof bytes, 2048};
  for (unsigned k = 0; k < sizeof blocks / sizeof *blocks; ++k) {
    unsigned n = blocks[k].size;
    for (unsigned i = 0; i < n; ++i) {
      unsigned dest = 513 + (i & 3);
      for (unsigned j = 0; j < n + 2; ++j) ((volatile unsigned char *)bytes)[dest - 1 + j] = 0xa5;
      if (blocks[k].make(32, &m, 0, dest, i, 0x17b) != dest || m.top != sizeof bytes) return 10;
      if (bytes[dest - 1] != 0xa5 || bytes[dest + n] != 0xa5) return 11;
      for (unsigned j = 0; j < n; ++j) {
        if (bytes[dest + j] != (j == i ? 0x7b : 0)) return 12;
      }
    }
  }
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
  for (unsigned i = 0; i < sizeof rows / sizeof *rows; ++i) {
    const unsigned *r = rows[i];
    for (unsigned sign = 0; sign < 2; ++sign) {
      if (ROW(32, &m, 0, 513 + r[0], 513, r[1], sign, i) != r[2 + sign] + i) return 5;
    }
  }
  trap = 1;
  ROW(32, &m, 0, 128, 16, 0, 1, 0);
  return 6;
}
'''


def strides():
    rng = random.Random(1036)
    mask = 2**32 - 1
    edges = [0, 1, 2, 3, 192, 2**31-1, 2**31, mask]
    pairs = [(x, y) for x in edges for y in edges if y]
    pairs.extend((rng.getrandbits(32), rng.randrange(1, 2**bits))
                 for bits in (8, 32) for _ in range(64))
    for x, y in pairs:
        a, b = (v if v < 2**31 else v - 2**32 for v in (x, y))
        q = abs(a) // abs(b)
        signed = -q if (a < 0) != (b < 0) else q
        yield '{%du, %du, %du, %du},\n' % (x, y, x // y, signed & mask)


def check(work):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / 'memory.c'
    blocks = ''.join(PACKED.replace('SIZE', str(n)) for n in SIZES)
    uses = ' + '.join(f'make{n}(1, 3).data[1]' for n in SIZES)
    src.write_text(blocks + SOURCE.replace('BLOCKS', uses))
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    run(ZIRAN, 'emit-native', 'app.zx', '-o', 'app.ll')
    ir = (work / 'app.ll').read_text()
    entries = {}
    info = json.loads(subprocess.check_output([ZIRAN, 'inspect', 'app.zx', '--details'], cwd=work))
    for index in re.findall(r'define internal i32 @zx_t(\d+)\(', ir):
        entries[info['functionTable'][int(index)]['name'].upper()] = index
    with (work / 'blocks.inc').open('w') as output:
        for n in SIZES:
            output.write(f'extern unsigned MAKE{n}(unsigned, Memory *, void *, unsigned, unsigned, unsigned);\n')
        output.write('static const struct { unsigned size; Make make; } blocks[] = {\n')
        for n in SIZES:
            output.write(f'  {{{n}, MAKE{n}}},\n')
        output.write('};\n')
    rows = list(strides())
    (work / 'rows.inc').write_text(''.join(rows))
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
        print(names[0], sum(SIZES), 'byte-array returns, 48 aggregate returns and indexed writes,', len(rows) * 2, 'strides and zero trap passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
