#!/usr/bin/env python3
"""Compare small integer and aggregate calls across the ARM base and VFP PCS.

Requires the asm-roundtrip cross roots, including Debian's libc6-dev-armel-cross,
linux-libc-dev-armel-cross and libgcc-14-dev-armel-cross for software arithmetic.
"""
import json
from pathlib import Path
import tempfile

from test_assembly_runtime import ZIRAN, run, run_exports

TYPES = '''
typedef signed char I8;
typedef unsigned char U8;
typedef short I16;
typedef unsigned short U16;
typedef struct { I8 a; U8 b; I16 c; } Small;
typedef struct { Small s; U16 u; I16 i; double d; } Large;
#define PARAMS I8 a, float x, U8 b, double y, I16 c, Small s, U16 u, Large l, float z
#define ARGS a, x, b, y, c, s, u, l, z
Small small(PARAMS);
Large large(PARAMS);
I8 byteResult(PARAMS);
U16 shortResult(PARAMS);
'''
SOURCE = '''
Small small(PARAMS) {
  Small out = {a + s.a - l.s.a, b + s.b + l.s.b, c + s.c - l.i + (int)(x - y + z)};
  return out;
}
Large large(PARAMS) {
  Large out;
  out.s = small(ARGS);
  out.u = u + l.u + b;
  out.i = c - l.s.c + a;
  out.d = l.d + x - y * 2 + z + a - b + c - u;
  return out;
}
I8 byteResult(PARAMS) { return small(ARGS).a; }
U16 shortResult(PARAMS) { return large(ARGS).u; }
'''


def check(work):
    src, image = work / 'pcs.c', work / 'pcs.zx'
    src.write_text(TYPES + SOURCE + 'int main(void) { return 0; }\n')
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    typed = {}
    for name in ('small', 'large', 'byteResult', 'shortResult'):
        _, body = [i for i, f in enumerate(info['functionTable'])
                   if f['module'] == info['root'] and f['name'] == name]
        typed[name.upper()] = body
    (work / 'pcs.h').write_text(TYPES)
    peer = work / 'reference.c'
    peer.write_text('#include "pcs.h"\n' + SOURCE)
    run_exports(work, image, 'assembly_pcs.c', [], '1024 small scalar and struct returns passed',
                hooks=['-O2'], typed=typed, peer=peer)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
