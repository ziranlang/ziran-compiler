#!/usr/bin/env python3
"""Exercise the external ZX call ABI with an independent C callback dispatcher."""
import math
from pathlib import Path
import platform
import re
import struct
import subprocess
import tempfile

from test_assembly_targets import CLANG, START, TARGETS, ZIRAN, remainder_pairs

SOURCE = '''function add(x: number): number {return x + 3.25;}
function sub(x: number): number {return x - 7.5;}
function apply(fn: (x:number)=>number, x:number): number {return ~fn(x);}
apply(add, 1); apply(sub, 2);
'''
ENTRY = '''
typedef double Callback(unsigned, void *, void *, double);
typedef union { unsigned long long bits; double number; Callback *fn; } Payload;
typedef struct { unsigned tag; Payload data; } Value;
typedef struct {
  void *parent;
  Value closure;
  void *registers, *locals;
  unsigned nregs, nlocals, line;
} Frame;
extern Callback ADD, SUB;
extern unsigned APPLY(Frame *, Value *, const Value *, Value *, unsigned);
static __attribute__((noreturn)) void finish(int);
static Frame frame;
static unsigned calls;
static Callback *expected;
static Payload input;
void zx_ir_call(Frame *ctx, Value *out, const Value *callee, const Value *args, unsigned n) {
  if (ctx != &frame || ctx->line != 3 || n != 1 || callee->tag != 6 ||
      callee->data.fn != expected || args->tag != 1 || args->data.bits != input.bits) finish(1);
  ++calls;
  out->data.number = callee->data.fn(32, 0, 0, args->data.number);
  out->tag = 1;
}
// Numeric results must stay on the generated path for every binary64 payload.
void zx_op_UNARY(Frame *f, const unsigned *a, unsigned n) { finish(2); }
void zx_op_TYPED_UNBOX(Frame *f, const unsigned *a, unsigned n) { finish(3); }
static const struct { Payload x; double result[2]; } cases[] = {
#include "cases.inc"
};
static int checks(void) {
  Value regs[16], args[2];
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
    for (unsigned j = 0; j < 2; ++j) {
      input = cases[i].x;
      expected = j ? SUB : ADD;
      args[0].tag = 6;
      args[0].data.fn = expected;
      args[1].tag = 1;
      args[1].data = input;
      frame.line = calls = 0;
      unsigned slot = APPLY(&frame, regs, args, 0, 2);
      if (calls != 1 || slot >= 16 || regs[slot].tag != 1 ||
          regs[slot].data.number != cases[i].result[j]) return 4;
    }
  }
  return 0;
}
'''


def complement(value):
    word = int(value) if math.isfinite(value) else 0
    return ((~word + 2**31) & 0xffffffff) - 2**31


def callback_rows():
    rows = []
    for x, _ in remainder_pairs():
        bits, = struct.unpack('<Q', struct.pack('<d', x))
        rows.append('{{%#xULL}, {%d, %d}},\n' % (bits, complement(x + 3.25), complement(x - 7.5)))
    return rows


def check(work):
    def run(*args):
        subprocess.run(args, cwd=work, check=True, timeout=30)

    src = work / 'callback.ts'
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src.name, '-o', 'app.zx')
    src.unlink()
    rows = callback_rows()
    (work / 'cases.inc').write_text(''.join(rows))
    (work / 'entry.c').write_text(ENTRY + START)
    for triple, emulator, names in TARGETS:
        run(ZIRAN, 'build', 'app.zx', '--target', 'asm', '--arch', names[0], '-o', 'app.s')
        listing = (work / 'app.s').read_text()
        target = '--target=' + triple
        run(CLANG, target, '-c', 'app.s', '-o', 'app.o')
        # The two typed leaves and their managed caller share the source unit.
        unit, = [u for u in re.findall(r'^zx_tu_([0-9a-f]+)_2:', listing, re.M)
                 if f'zx_tu_{u}_1:' in listing and f'fn_zxu_{u}_3:' in listing]
        run(CLANG, target, '-fuse-ld=lld', '-ffreestanding', '-nostdlib', '-static',
            '-Wl,--gc-sections', '-O2', f'-DADD=zx_tu_{unit}_1', f'-DSUB=zx_tu_{unit}_2',
            f'-DAPPLY=fn_zxu_{unit}_3', 'entry.c', 'app.o', '-o', 'check')
        runner = [] if platform.machine() in names else [emulator]
        run(*runner, './check')
        print(names[0], len(rows) * 2, 'indirect calls passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
