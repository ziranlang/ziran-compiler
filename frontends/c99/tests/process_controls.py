"""Verify the kernel limits of separate native and ZX children on Linux."""
import os
from pathlib import Path
import resource
import select
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().with_suffix('.c')
SDK = SOURCE.parents[5]


def verify(*command):
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as child:
        try:
            if not select.select([child.stdout], [], [], 15)[0]:
                raise TimeoutError(command)
            message = child.stdout.readline()
            if message != b'limits applied\n':
                raise RuntimeError(command, message, child.poll())
            limits = resource.prlimit(child.pid, resource.RLIMIT_CORE)
            if limits != (0, 0):
                raise RuntimeError(command, limits)
            child.communicate(b'X', timeout=10)
            if child.returncode:
                raise RuntimeError(command, child.returncode)
        finally:
            if child.poll() is None:
                child.kill()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='process-controls-') as tmp:
        native = Path(tmp) / 'native'
        image = Path(tmp) / 'controls.zx'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-Wall', '-Werror',
                        SOURCE, '-o', native], check=True)
        verify(native)
        subprocess.run([SDK / 'build/ziran-compile', 'encode', SOURCE, '-o', image],
                       env=dict(os.environ, ZIRAN_ROOT=str(SDK)), check=True)
        subprocess.run([SDK / 'spec/zx-spec/build/zx01-check', image], check=True)
        verify(SDK / 'build/ziran-run', image)
        print('PASS native and saved ZX process controls and kernel core limits')
