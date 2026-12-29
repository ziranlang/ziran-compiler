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
export function ranked(x: number, a: boolean, b: boolean): number {
  if (a) return x + 10.25 + 9.25 + 8.25 + 7.25 + 6.25 + 5.25 + 4.25 + 3.25 + 2.25 + 1.25;
  if (b) return x - 10.25 - 9.25 - 8.25 - 7.25 - 6.25 - 5.25 - 4.25 - 3.25 - 2.25 - 1.25;
  return x * 10.25 * 9.25 * 8.25 * 7.25 * 6.25 * 5.25 * 4.25 * 3.25 * 2.25 * 1.25;
}
export function main() {
  print(choose(-1), choose(0), choose(1), choose(2) > 125.25);
}
'''


def f64_constants(function):
    """The f64 constants of a decoded function as (block, value) pairs."""
    found = []
    for index, block in enumerate(function['blocks']):
        for instruction in block['instructions']:
            if instruction['op'] == 'const' and instruction['type'] == 'f64':
                low, high = instruction['operands'][-2:]
                value, = struct.unpack('<d', struct.pack('<II', low, high))
                found.append((index, value))
    return found


def check(compiler, runner, root):
    source, image = root / 'branch.ts', root / 'branch.zx'
    source.write_text(SOURCE)
    subprocess.run([compiler, 'encode', source, '-o', image], check=True)
    # The compiler's checked reader decodes the current ZX01 layout; this
    # check reads its graph instead of a second copy of the wire format.
    graph = json.loads(subprocess.check_output([compiler, 'inspect', image, '--graph']))
    function, = [f for f in graph['graph']['functions'] if f['name'] == 'choose']
    constants = f64_constants(function)
    # The repeated double is one constant in the entry block, shared by
    # three branches; the adjacent double stays distinct and local to its
    # one use.
    repeated = [block for block, value in constants if value == 123.25]
    separate = [block for block, value in constants if value == 123.25000000000001]
    assert repeated == [0], constants
    assert len(separate) == 1 and separate[0] != 0, constants
    # Ten equally frequent literals in descending encounter order compete
    # for eight slots. Their low words match, so high words break the tie.
    ranked, = [f for f in graph['graph']['functions'] if f['name'] == 'ranked']
    entries = [value for block, value in f64_constants(ranked) if block == 0]
    assert entries == [i + 0.25 for i in range(1, 9)], entries
    output = subprocess.check_output([runner, image], text=True)
    assert output == '122.25 -123.25 123.25 true\n', repr(output)
    print('PASS ZX01 shared entry constant and adjacent f64 on four paths')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(directory))
