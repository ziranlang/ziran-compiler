"""Check exact ZX01 literal sharing across branches with a supplied compiler and runner."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


SOURCE = '''import { print } from "ziran";
export function choose(x: number): number {
  if (x < 0) return x + 123.25;
  if (x === 0) return x - 123.25;
  if (x === 1) return x * 123.25;
  return x + 123.25000000000001;
}
export function main() {
  print(choose(-1), choose(0), choose(1), choose(2) > 125.25);
}
'''


def check(compiler, runner, root):
    source, image = root / 'branch.ts', root / 'branch.zx'
    source.write_text(SOURCE)
    subprocess.run([compiler, 'encode', source, '-o', image], check=True)
    data = image.read_bytes()
    info = json.loads(subprocess.check_output([compiler, 'inspect', image, '--details']))
    function, = [f for f in info['functionTable'] if f['name'] == 'choose']
    start = function['offset']
    body = data[start:start + function['size']]
    # Each constant is one header and two little-endian f64 words. The
    # adjacent double must stay distinct and local to its one use.
    params, = struct.unpack_from('<I', body, 20)
    pos = 24 + 4 * params
    count, = struct.unpack_from('<I', body, pos)
    pos += 4
    for _ in range(count):
        header, = struct.unpack_from('<I', body, pos)
        pos += 4 * (1 + (header >> 16))
    repeated = struct.pack('<Id', 0x00020701, 123.25)
    separate = struct.pack('<Id', 0x00020701, 123.25000000000001)
    assert body.count(repeated) == 1 and repeated in body[:pos]
    assert body.count(separate) == 1 and separate in body[pos:]
    output = subprocess.check_output([runner, image], text=True)
    assert output == '122.25 -123.25 123.25 true\n', repr(output)
    print('PASS ZX01 shared entry constant and adjacent f64 on four paths')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(directory))
