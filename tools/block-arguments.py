"""Check forwarded ZX01 edges, loop-carried swaps and frame pressure."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


SOURCE = r'''
#include <stdio.h>

static int scan(int limit, int seed) {
  int left = seed, right = seed + 3;
  for (int i = 0; i < limit; ++i) {
    if (i % 5 == 0) {
      int tmp = left;
      left = right;
      right = tmp;
      continue;
    }
    if (i % 3 == 0) {
      left += i;
    } else {
      right -= i;
    }
    if (left > 80) {
      break;
    }
    {
      int value = left + 2 * right;
      if (i % 2) left = value % 97;
    }
  }
  return left * 101 + right;
}

int main(void) {
  for (int n = 0; n < 36; ++n) {
    printf("%d %d\n", scan(n, 7), scan(n, -11));
  }
  return 0;
}
'''


def scan(limit, seed):
    left, right = seed, seed + 3
    for i in range(limit):
        if i % 5 == 0:
            left, right = right, left
            continue
        if i % 3 == 0:
            left += i
        else:
            right -= i
        if left > 80:
            break
        if i % 2:
            value = left + 2 * right
            # C truncates signed division toward zero.
            left = abs(value) % 97 * (-1 if value < 0 else 1)
    return left * 101 + right


def check(compiler, runner, root):
    source, image = root / 'loop.c', root / 'loop.zx'
    source.write_text(SOURCE)
    subprocess.run([compiler, 'encode', source, '-o', image], check=True)
    info = json.loads(subprocess.check_output([compiler, 'inspect', image, '--details']))
    body, = [f for f in info['functionTable'] if f['name'] == 'scan' and f['result'] == 'number']
    expected = ''.join(f'{scan(n, 7)} {scan(n, -11)}\n' for n in range(36))
    actual = subprocess.check_output([runner, image], text=True, timeout=30)
    assert actual == expected, (actual, expected)
    # Forwarded SSA values must not retain the reader's monotonic discovery
    # frame: dead temporaries are reused and persistent homes follow the
    # measured scratch range. Keep both compact-image and frame bounds.
    assert body['size'] <= 392 and body['registers'] <= 12, body
    print(f"PASS ZX01 loop, branch, scope exit and block arguments: "
          f"{body['size']} bytes, {body['registers']} registers; 72 scan results")


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(directory))
