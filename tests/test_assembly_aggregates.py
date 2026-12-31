#!/usr/bin/env python3
"""Compare aggregate and callback calls from saved ZX with target C ABI calls."""
import json
from pathlib import Path
import tempfile

from test_assembly_runtime import ZIRAN, run, run_exports

SOURCE = '''
typedef struct { unsigned short x, y; } Tiny;
typedef struct { unsigned key; double x; unsigned long long y; } Big;
typedef struct __attribute__((packed)) { unsigned char tag; double x; unsigned code; } Dense;
typedef Big (*Transform)(Tiny, Big, Dense, unsigned, double, double, double,
                         double, double, double, double, double, double);
Big shift(Tiny t, Big b, Dense p, unsigned i, double a, double c, double d,
          double e, double f, double g, double h, double j, double k) {
  b.x += p.x + a - c + d - e + f - g + h - j + k;
  b.y ^= p.code + t.y;
  b.key += i + p.tag + t.x;
  return b;
}
Big invoke(Transform fn, Tiny t, Big b, Dense p, unsigned i, double x) {
  return fn(t, b, p, i, 1, 2, 3, 4, 5, 6, 7, 8, x);
}
Tiny small(Tiny v, int n) {
  v.x += n;
  v.y -= n;
  return v;
}
'''
MAIN = '''
int main(void) {
  Tiny t = {1, 2};
  Big b = {3, 4, 5};
  Dense p = {6, 7, 8};
  Big result = invoke(shift, small(t, 2), b, p, 9, 10);
  return result.key;
}
'''


def check(work):
    src = work / 'aggregate.c'
    image = work / 'aggregate.zx'
    src.write_text(SOURCE + MAIN)
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    defines = []
    typed = {}
    for name in ('shift', 'invoke', 'small'):
        _, body = [i for i, f in enumerate(info['functionTable'])
                         if f['module'] == info['root'] and f['name'] == name]
        if name in ('small', 'shift'):
            typed['DIRECT_' + name.upper()] = body
        defines.append(f'-D{name.upper()}={body}')
    (work / 'reference.inc').write_text(SOURCE)
    run_exports(work, image, 'assembly_aggregates.c', defines,
                '128 typed, 64 small and 128 indirect aggregate returns passed', typed=typed)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
