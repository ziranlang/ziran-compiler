"""Check exact host bytes through a validated, saved C99 image."""
import os
from pathlib import Path
import subprocess
import tempfile

source = Path(__file__).resolve().with_suffix('.c')
root = source.parents[5]
os.environ['ZIRAN_ROOT'] = str(root)
driver = root / 'build/ziran-compile'
with tempfile.TemporaryDirectory(prefix='process-read-') as directory:
    tmp = Path(directory)
    image = tmp / 'read.zx'
    subprocess.run([driver, 'build', source, '--target', 'zx', '-o', image],
                   cwd=root, check=True)
    subprocess.run([root / 'spec/zx-spec/build/zx01-check', image], check=True)

    def check(path, expected, stdin=b''):
        actual = subprocess.check_output(
            [driver, 'run', image, '--', path, tmp / 'missing'],
            cwd=root, input=stdin, timeout=20)
        assert actual == expected, (path, len(actual), len(expected))

    payload = bytes(range(256)) * 513 + b'\x00tail\x00'
    file = tmp / 'binary'
    file.touch()
    check(file, b'')
    file.write_bytes(payload)
    link = tmp / 'link'
    link.symlink_to(file)
    check(link, payload)
    check('/dev/stdin', payload, payload)
