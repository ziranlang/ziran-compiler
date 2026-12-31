#!/usr/bin/env python3
"""Check loop-invariant fields of stack arrays with mixed signed and unsigned indices."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdio.h>
typedef struct { double x, y, z; } Row;
#define KERNEL(NAME, FIELD) \
__attribute__((noinline)) double NAME(const Row *in, unsigned n, int pivot) { \
  Row a[16]; \
  for (unsigned i = 0; i < n; i++) a[i] = in[i]; \
  Row *p = &a[pivot]; \
  for (unsigned j = 0; j < n; j++) { \
    Row *q = &a[j]; \
    q->FIELD += p->x * q->z; \
  } \
  double s = 0; \
  for (unsigned j = 0; j < n; j++) s += a[j].FIELD; \
  return s; \
}
KERNEL(disjoint, y)
KERNEL(overlapping, x)
int main(void) {
  Row a[16];
  for (int i = 0; i < 16; i++) { a[i].x = i + 1; a[i].y = -i; a[i].z = 1.0 / (i + 3); }
  printf("%a\n", disjoint(a, 0, 16));
  for (int n = 1; n <= 16; n++)
    for (int i = 0; i < n; i++)
      printf("%a %a\n", disjoint(a, n, i), overlapping(a, n, i));
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-fields-') as folder:
        root = Path(folder)
        (root / 'fields.c').write_text(SOURCE)
        for command, name in ((['cc', '-O0'], 'host'), ([compiler, 'cc', '-O2'], 'ziran')):
            subprocess.run([*command, 'fields.c', '-o', name], cwd=root, check=True)
        assert subprocess.check_output([root / 'host']) == subprocess.check_output([root / 'ziran'])
        code = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', '-Mintel', '--disassemble=disjoint', 'ziran'],
                                       cwd=root, text=True)
        # The pivot load must precede the back edge target of the updating loop.
        lines = re.findall(r'^\s*([0-9a-f]+):\s*([^\n]+)', code, re.M)
        ops = {int(addr, 16): op for addr, op in lines}
        multiply, = (at for at, op in ops.items() if op.startswith('mulsd'))
        load, = (at for at, op in ops.items() if re.match(r'movsd\s+xmm\d+,', op))
        for at, op in ops.items():
            branch = re.match(r'j\w+\s+([0-9a-f]+)\b', op)
            if branch and int(branch[1], 16) <= multiply < at:
                assert load < int(branch[1], 16), code
                break
        else:
            raise AssertionError(code)
    print('PASS disjoint and overlapping fields, zero trips and mixed indices')


if __name__ == '__main__':
    main()
