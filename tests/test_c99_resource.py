"""Build and run a C99 catalog with ordinary and batched imports."""
from pathlib import Path
import subprocess
import tempfile


SDK = Path(__file__).resolve().parents[3]
ENTRY = Path(__file__).with_name('c99_resource.c').resolve()


def test_catalog():
    atlas = (SDK / 'modules/icons/assets/ui.webp').read_bytes()
    with tempfile.TemporaryDirectory(prefix='c99-resource-') as directory:
        image = Path(directory) / 'catalog.zx'
        ordinary = None
        for options in ([], ['--gpu']):
            subprocess.run([SDK / 'ziran', 'build', ENTRY, '--target', 'zx', '-o', image,
                            *options], check=True)
            data = image.read_bytes()
            assert data.count(atlas) == 1
            if ordinary is not None:
                assert ordinary == data
            ordinary = data
            output = subprocess.check_output([SDK / 'ziran', 'run', image], text=True)
            assert output.strip().endswith('icons, home 14, image/webp'), output
            print(output.strip())


if __name__ == '__main__':
    test_catalog()
