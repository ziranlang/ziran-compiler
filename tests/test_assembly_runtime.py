#!/usr/bin/env python3
"""Link exported ZX against the production runtime. Requires the SDK's
asm-roundtrip tools, Clang/LLD 19, Linux cross sysroots and QEMU user mode.
"""
import json
from pathlib import Path
import re
import sys
import tempfile

from test_assembly_callbacks import SOURCE, callback_rows

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / 'tests/asm-roundtrip'))
from verify import CLANG, EXPORTS, TARGETS, ZIRAN, arm_mode, assemble, run, runtime_objects


CAPTURES = '''
function counter(seed: number): (x: number) => number {
  let total = seed;
  return (x: number) => { total += x; return total; };
}
apply(counter(0), 1);
type Host = (fn: (x: number) => number, x: number, flag: boolean, text: string,
             delta: number, a: number, b: boolean, c: number, d: number, e: number) => number;
export function bridge(host: Host, x: number): number {
  const callback = counter(x);
  return host(callback, x, true, "ZX", -2.25, 5, false, 7, 8, x + 9.5);
}
export function raiseValue(x: number): number { throw x; }
'''


def check(work):
    src = work / 'callback.ts'
    image = work / 'callback.zx'
    src.write_text(SOURCE + CAPTURES)
    run(ZIRAN, 'build', src, '-o', image)
    src.unlink()
    info = json.loads(run(ZIRAN, 'inspect', image, '--details').stdout)
    ids = {f['name']: i for i, f in enumerate(info['functionTable']) if f['module'] == info['root']}
    names = ('apply', 'add', 'sub', 'counter', 'bridge', 'raiseValue')
    defines = [f'-D{name.upper()}={ids[name]}' for name in names]
    rows = callback_rows()
    (work / 'cases.inc').write_text(''.join(rows))
    message = (f'{len(rows) * 2} direct-closure, 64 captured, 32 reentrant calls and '
               '16 exception/recovery pairs passed')
    run_exports(work, image, 'assembly_runtime.c', defines, message, ['-Wl,--wrap=zx_ir_call'])


def run_exports(work, image, harness, defines, message, hooks=(), typed=None, peer=None):
    runtimes = {}
    for target, arch in EXPORTS.items():
        if arch not in runtimes:
            runtimes[arch] = runtime_objects(arch, work)
        flags, objects = runtimes[arch]
        listing = work / (target + '.s')
        run(ZIRAN, 'build', image, '--target', 'asm', '--arch', target, '-o', listing)
        obj = listing.with_suffix('.o')
        assemble(arch, listing, obj)
        symbols = []
        if typed:
            text = listing.read_text()
            for name, index in typed.items():
                symbol, = re.findall(rf'^(zx_tu_[0-9a-f]+_{index}):', text, re.M)
                symbols.append(f'-D{name}={symbol}')
        # Compile an independent caller in the opposite ARM instruction set.
        # The harness and generated ZX entry share the selected mode.
        extra = []
        if peer:
            peer_obj = work / (target + '-peer.o')
            mode = arm_mode(target)
            other = {'-mthumb': '-marm', '-marm': '-mthumb'}
            run(CLANG, *flags, *(other[m] for m in mode), '-O2', '-c', peer, '-o', peer_obj)
            if mode:
                for part in (obj, peer_obj):
                    attrs = run('readelf', '-A', part).stdout
                    vfp = b'Tag_ABI_VFP_args: VFP registers' in attrs
                    if vfp != (arch == 'arm32') or (arch == 'armel' and b'Tag_FP_arch' in attrs):
                        raise AssertionError(f'{part} has unexpected ARM ABI: {attrs!r}')
            extra = [*mode, peer_obj]
        exe = work / target
        run(CLANG, *flags, '-fuse-ld=lld-19', '-static', '-Wl,--gc-sections',
            *extra, *hooks, *defines, *symbols, '-I', work, HERE / harness,
            obj, *objects, '-lm', '-pthread', '-o', exe)
        run(*TARGETS[arch][1], exe, expected=0)
        print(target, message, flush=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
