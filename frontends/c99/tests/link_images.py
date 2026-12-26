"""Compare TSX images against a baseline directory saved before rebuilding."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('--save', action='store_true', help='Write new reference images')
    args = parser.parse_args()
    sdk = Path(__file__).resolve().parents[5]
    with tempfile.TemporaryDirectory() as tmp:
        for app in ('mui', 'material-gallery'):
            image = Path(tmp) / f'{app}.zx'
            subprocess.run([sdk / 'build/ziran-compile', 'encode', f'examples/{app}/main.tsx',
                            '-o', image], cwd=sdk, env=dict(os.environ, ZIRAN_ROOT=str(sdk)),
                           check=True)
            reference = args.baseline / image.name
            if args.save:
                args.baseline.mkdir(parents=True, exist_ok=True)
                with reference.open('xb') as output:
                    output.write(image.read_bytes())
            elif image.read_bytes() != reference.read_bytes():
                raise SystemExit(f'{app}: image bytes differ')
            print(app, image.stat().st_size, 'bytes', 'saved' if args.save else 'matched')


if __name__ == '__main__':
    main()
