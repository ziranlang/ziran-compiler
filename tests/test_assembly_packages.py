#!/usr/bin/env python3
"""Exercise imported C package bodies through TS exports and the real ZX runtime."""
import json
import math
from pathlib import Path
import tempfile

from test_assembly_runtime import ZIRAN, run, run_exports

PALETTE = '''
import { gcd, isqrt, div_ceil } from "ziran/math/math";
import { encodeHex } from "ziran/bytes/hex";
export function channels(a: number, b: number): string {
  return encodeHex([gcd(a, b) % 256, isqrt(a) % 256, div_ceil(a, b) % 256]);
}
'''

SOURCE = '''
import { channels } from "./palette";
import { rgb } from "ziran/color/rgb";
import { encodeHex, decodeHex, isHex } from "ziran/bytes/hex";
export function swatch(a: number, b: number): string {
  const values = decodeHex(channels(a, b));
  if (!values) return "invalid";
  return rgb(values[0], values[1], values[2]);
}
export function paint(r: number, g: number, b: number) { return rgb(r, g, b); }
export function encode(x: number[]) { return encodeHex(x); }
export function decode(x: string) { return decodeHex(x); }
export function valid(x: string, n: number) { return isHex(x, n); }
'''


def check(work):
    src = work / 'main.ts'
    image = work / 'app.zx'
    palette = work / 'palette.ts'
    palette.write_text(PALETTE)
    src.write_text(SOURCE)
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    palette.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    table = info['functionTable']
    ids = {f['name']: i for i, f in enumerate(table) if f['module'] == info['root']}
    defines = [f'-D{name.upper()}={ids[name]}' for name in ('swatch', 'paint', 'encode', 'decode', 'valid')]
    channel, = [str(i) for i, f in enumerate(table) if f['name'] == 'channels']
    bodies = [channel]
    for path, names in [('color/rgb.c', ('zx_color_rgb', 'zx_color_rgb_format')),
                        ('math/numeric.c', ('zx_math_gcd', 'zx_math_isqrt', 'zx_math_div_ceil')),
                        ('bytes/bytes.c', ('zx_bytes_encode_hex', 'zx_bytes_decode_hex',
                                           'zx_bytes_is_hex', 'encode', 'hex_chunk'))]:
        module = next(i for i, m in enumerate(info['modules']) if m['id'] == 'package://ziran/' + path)
        for name in names:
            matches = [str(i) for i, f in enumerate(table) if f['module'] == module and f['name'] == name]
            if not matches:
                raise AssertionError(f'Missing {path} body {name}')
            bodies.extend(matches)
    defines.append('-DPACKAGE_IDS=' + ','.join(bodies))
    # Straddle recursive encode's 32-byte leaf size and its first two splits.
    sizes = (0, 1, 2, 31, 32, 33, 63, 64, 65, 127, 128, 129, 257)
    with (work / 'cases.inc').open('w') as cases:
        for n in sizes:
            data = bytes((73 * i + n) % 256 for i in range(n))
            cases.write(f'  {{{n}, "{data.hex()}"}},\n')
    # Perfect squares and adjacent integers exercise the rounded sqrt correction.
    pairs = [(0, 0), (0, 17), (987, 610), (65535, 0), (2**53 - 1, 32767)]
    pairs.extend((root**2 + d, b) for root in (15, 256, 65535, 2**26 + 1)
                 for d in (-1, 0, 1) for b in (3, 127, 256))
    with (work / 'swatches.inc').open('w') as cases:
        for a, b in pairs:
            channels = (math.gcd(a, b), math.isqrt(a), math.ceil(a / b) if b else 0)
            color = bytes(v % 256 for v in channels).hex()
            cases.write(f'  {{{a}, {b}, "#{color}"}},\n')
    run_exports(work, image, 'assembly_packages.c', defines,
                f'{len(pairs)} cross-module swatches, RGB, {len(sizes)} hex vectors and invalid inputs passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
