"""Compare the C-free portable compiler with the host's source compilation."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import bootstrap
from library_records import ensure, groups_for, HOST, ROOT


OTHER = {
    'calc.go': 'package main\nimport "fmt"\nfunc main() { x := []int{2,3}; fmt.Println(x[0]+x[1]) }',
    'Main.java': 'class Main { public static void main(String[] args) { int x = 3; System.out.println("x=" + x); } }',
    'main.kt': 'fun main() { println("Hello World") }',
    'branches.ps': (Path(__file__).resolve().parents[1] / 'frontends/pascalscript/tests/branches.ps').read_text(),
}


def selected(languages, probes):
    ensure(languages)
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
            if isinstance(text, Path):
                source = text
            else:
                source = work / name
                source.write_text(text + '\n')
            native, guest = work / (name + '.native.zx'), work / (name + '.guest.zx')
            args = ['build', source, '--target', 'zx', '-o']
            subprocess.run([HOST, *args, native], check=True, env=env, stdout=subprocess.DEVNULL)
            subprocess.run([HOST, 'run', image, '--', *args, guest], check=True, env=env)
            assert guest.read_bytes() == native.read_bytes(), name
            print(name, guest.stat().st_size, 'identical', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, nargs='?')
    parser.add_argument('--group', choices=['go', 'jvm', 'lua', 'pascal', 'python', 'typescript'], default='go')
    args = parser.parse_args()
    if args.image:
        check(args.image.resolve(), groups_for({'typescript'})['javascript'][0])
    elif args.group == 'typescript':
        from test_tree_boundaries import OBJECT_CASES
        selected({'typescript'}, OBJECT_CASES)
    elif args.group == 'jvm':
        selected({'java', 'kotlin', 'typescript'}, {
            **{name: ROOT / 'src/compiler/frontends/kotlin/tests' / name for name in (
                'BinaryInput.kt', 'Background.kt', 'Format.kt', 'Selectors.kt', 'Sets.kt')},
            'Lines.kt': ROOT / 'src/compiler/frontends/kotlin/tests/Lines.kt',
            'Lines.java': ROOT / 'src/compiler/frontends/java/tests/Lines.java',
            'SharedJvm.kt': ROOT / 'src/compiler/frontends/kotlin/tests/SharedJvm.kt',
            'Main.java': ROOT / 'src/compiler/frontends/java/tests/Main.java',
            'simple.java': OTHER['Main.java'], 'main.kt': OTHER['main.kt'],
        })
    elif args.group == 'python':
        selected({'python', 'typescript'}, {
            'main.py': ROOT / 'src/compiler/frontends/python/tests/main.py',
            'patterns.py': 'import re\nprint(re.search("[0-9]+", "x42").group(0))',
            'receiver.py': 'class C:\n    def add(self, x): return x + 1\nfn = C().add\nprint(fn(41))',
            'points.py': "s = 'a😀b'\nprint(s[1])",
            'methods.py': "import struct\ns = ' a😀b '\nprint(s.strip()[1])",
            'comprehension.py': 'print([i for i in range(4)])',
            'bytes.py': 'print(bytearray([2, 3]))',
            'formatted.py': 'print("{}".format(2))',
            'objects.py': 'import json\nprint(json.dumps([2, 3]))',
            'binary.py': 'import struct\nprint(struct.pack("i", 42))',
        })
    elif args.group == 'lua':
        groups = groups_for({'lua'})
        selected({'lua'}, {**groups['lua'][0], **groups['lua-json'][0]})
    elif args.group == 'pascal':
        selected({'pascalscript', 'typescript'}, {
            'branches.ps': OTHER['branches.ps'],
            'pointers.ps': ROOT / 'src/compiler/frontends/pascalscript/tests/pointers.ps',
        })
    else:
        selected({'go', 'typescript'}, {
            **groups_for({'go'})['javascript'][0], 'calc.go': OTHER['calc.go'],
            'bytes.go': ROOT / 'src/compiler/frontends/go/tests/bytes.go',
        })
