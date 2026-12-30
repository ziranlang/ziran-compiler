"""Compare the C-free portable compiler with the host's source compilation."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from library_records import HOST, PROBES, ROOT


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
    parser.add_argument('image', type=Path)
    check(parser.parse_args().image.resolve(), PROBES)
