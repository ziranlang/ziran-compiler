#!/usr/bin/env python3
"""Compare saved ZX variadic callbacks to a separate target C translation unit."""
import json
from pathlib import Path
import tempfile

from test_assembly_runtime import ZIRAN, run, run_exports

TYPES = '''
typedef unsigned long long Word;
typedef struct { float x, y, z; } Triple;
typedef struct { double value; Word bits; } Pair;
typedef Pair (*Callback)(unsigned, double, ...);
Pair collect(unsigned key, double first, ...);
Pair invoke(Callback fn, unsigned key, double first);
'''

SOURCE = '''
#include <stdarg.h>
Pair collect(unsigned key, double first, ...) {
  va_list ap, saved;
  va_start(ap, first);
  int small = va_arg(ap, int);
  double promoted = va_arg(ap, double);
  va_copy(saved, ap);
  Word bits = va_arg(ap, Word);
  Triple v = va_arg(ap, Triple);
  Pair out = va_arg(ap, Pair);
  out.value += first + small + promoted + v.x - v.y + v.z;
  for (int i = 0; i < 9; ++i) {
    unsigned n = va_arg(ap, unsigned);
    double x = va_arg(ap, double);
    out.value += x * (i + 1);
    out.bits ^= (Word)n << (i * 4);
  }
  out.bits += (bits ^ key) + va_arg(saved, Word);
  va_end(saved);
  va_end(ap);
  return out;
}
Pair invoke(Callback fn, unsigned key, double first) {
  signed char small = (int)(key & 127) - 64;
  float f = first * 0.25;
  Triple v = {f + 1, f * 2, f - 3};
  Pair p = {first - 4, 0x87654321fedcba98ULL + key};
  return fn(key, first, small, f, 0xabcdef0123456789ULL - key, v, p,
            key, first, key+1, first-1, key+2, first+2, key+3, first-3,
            key+4, first+4, key+5, first-5, key+6, first+6, key+7, first-7,
            key+8, first+8);
}
'''


def check(work):
    src = work / 'variadic.c'
    image = work / 'variadic.zx'
    src.write_text(TYPES + SOURCE + 'int main(void) { return 0; }\n')
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    ids = {}
    for name in ('collect', 'invoke'):
        _, ids[name] = [i for i, f in enumerate(info['functionTable'])
                        if f['module'] == info['root'] and f['name'] == name]
    (work / 'variadic.h').write_text(TYPES)
    reference = work / 'reference.c'
    reference.write_text('#include "variadic.h"\n' + SOURCE)
    defines = [f'-D{name.upper()}={index}' for name, index in ids.items()]
    run_exports(work, image, 'assembly_variadic.c', defines,
                '256 mixed variadic callbacks passed', hooks=['-O2', reference],
                typed={'ENTRY': ids['collect']})


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
