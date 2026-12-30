"""Generate compiler-private SDK records by lowering ordinary programs before link."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HOST = ROOT / 'build/ziran-compile'
DEFAULT = ROOT / 'build/library-records'
LUA = {
    'total.lua': (ROOT / 'examples/lua-total/main.lua').read_text(),
    'families.lua': 'print(type(_G))',
}
PROBES = {
    'operands.ts': (ROOT / 'examples/lua-total/main.ts').read_text(),
    'console.ts': 'function plus(a: any,b: any){return a+b} console.log(plus("3",4), +"2.3e4", (plus("3",4) & 7), [1,2].join("-"));',
    'simple.ts': 'function show(a: any){console.log(a)} show({x: 1});',
}


def generate_group(output, probes):
    output.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_PRELINK_WRITE=str(output.resolve()))
    env.pop('ZIRAN_PRELINK_READ', None)
    with tempfile.TemporaryDirectory(prefix='library-probes-') as directory:
        for name, text in probes.items():
            source = Path(directory) / name
            source.write_text(text + '\n')
            subprocess.run([HOST, 'build', source, '--target', 'zx', '-o', source.with_suffix('.zx')],
                           env=env, check=True, stdout=subprocess.DEVNULL)


def generate(output):
    generate_group(output, PROBES)
    # Dynamic Lua also lowers JS helpers with globals owned by number_format.c.
    # Keep the independent JS records available to non-Lua builds throughout.
    with tempfile.TemporaryDirectory(dir=output, prefix='lua-') as directory:
        staging = Path(directory)
        generate_group(staging, LUA)
        for record in staging.glob('lua-*.zlib'):
            record.replace(output / record.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-o', '--output', type=Path, default=DEFAULT)
    generate(parser.parse_args().output)
