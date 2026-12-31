#!/usr/bin/env python3
"""Execute a Thumb-2 typed body with the initialized ARMv7 ZX runtime under QEMU."""
import json
from pathlib import Path
import re
import sys
import tempfile

# Reuse the SDK's cross-runtime setup, stack checks and input/exit-code pairs.
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests/asm-roundtrip'))
import verify


def main(work):
    source = work / 'control.arm.s'
    image = work / 'control.zx'
    listing = work / 'thumb.s'
    obj = work / 'thumb.o'
    verify.run(verify.CLANG, '--target=' + verify.TARGETS['arm32'][0], '-ffreestanding',
               '-O2', '-fno-unroll-loops', '-S', verify.HERE / 'control.c', '-o', source)
    verify.run(verify.ZIRAN, 'build', source, '-o', image)
    source.unlink()
    info = json.loads(verify.run(verify.ZIRAN, 'inspect', image, '--details').stdout)
    index, = [i for i, fn in enumerate(info['functionTable']) if fn['name'] == '__c_main']
    verify.run(verify.ZIRAN, 'build', image, '--target', 'asm', '--arch', 'thumb2', '-o', listing)
    verify.assemble('arm32', listing, obj)
    # A Thumb mapping symbol alone could describe Thumb-1. Check that the typed
    # function itself contains a wide instruction encoded as two halfwords.
    code = verify.run('llvm-objdump-19', '-d', obj).stdout.decode()
    body = re.search(rf'<zx_tu_[0-9a-f]+_{index}>:\n(.*?)(?:\n\n|\Z)', code, re.S)
    assert body and re.search(r': [0-9a-f]{4} [0-9a-f]{4}\s+\w+\.w\b', body[1]), code[:500]
    runtime = verify.runtime_objects('arm32', work)
    verify.execute_export('arm32', obj, index, verify.CONTROL, runtime)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        main(Path(folder))
