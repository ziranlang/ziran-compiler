"""Compare the C-free portable compiler with the host's source compilation."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import bootstrap
from library_records import HOST, PROBES, ROOT


OTHER = {
    'calc.go': 'package main\nimport "fmt"\nfunc main() { x := []int{2,3}; fmt.Println(x[0]+x[1]) }',
    'Main.java': 'class Main { public static void main(String[] args) { int x = 3; System.out.println("x=" + x); } }',
    'main.kt': 'fun main() { println("Hello World") }',
    'branches.ps': (Path(__file__).resolve().parents[1] / 'frontends/pascalscript/tests/branches.ps').read_text(),
}


def selected(languages, probes):
    inputs = bootstrap.sources(languages)
    assert 'src/compiler/core/without_c99.c' in inputs
    assert not any('/frontends/c99/' in name for name in inputs)
    with tempfile.TemporaryDirectory(prefix='selected-compiler-') as folder:
        image = Path(folder) / 'compiler.zx'
        subprocess.run([HOST, 'build', *inputs, *bootstrap.portable_options(languages),
                        '--target', 'zx', '-o', image], cwd=ROOT, check=True,
                       env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
        check(image, probes)


def check(image, probes):
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), ZIRAN_COMPILER_PROFILE='0')
    for key in ('ZIRAN_PRELINK_WRITE', 'ZIRAN_PRELINK_READ'):
        env.pop(key, None)
    with tempfile.TemporaryDirectory(prefix='portable-records-') as directory:
        work = Path(directory)
        for name, text in probes.items():
            source = work / name
            source.write_text(text + '\n')
            native, guest = source.with_suffix('.native.zx'), source.with_suffix('.guest.zx')
            args = ['build', source, '--target', 'zx', '-o']
            subprocess.run([HOST, *args, native], check=True, env=env, stdout=subprocess.DEVNULL)
            subprocess.run([HOST, 'run', image, '--', *args, guest], check=True, env=env)
            assert guest.read_bytes() == native.read_bytes(), name
            print(name, guest.stat().st_size, 'identical', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, nargs='?')
    parser.add_argument('--group', choices=['go', 'jvm', 'lua', 'pascal'], default='go')
    args = parser.parse_args()
    if args.image:
        check(args.image.resolve(), PROBES)
    elif args.group == 'jvm':
        selected({'java', 'kotlin', 'typescript'}, {key: OTHER[key] for key in ('Main.java', 'main.kt')})
    elif args.group == 'lua':
        selected({'lua'}, {'main.lua': (ROOT / 'examples/lua-total/main.lua').read_text()})
    elif args.group == 'pascal':
        selected({'pascalscript', 'typescript'}, {'branches.ps': OTHER['branches.ps']})
    else:
        selected({'go', 'typescript'}, {**PROBES, 'calc.go': OTHER['calc.go']})
