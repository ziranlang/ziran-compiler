"""Exercise Linux session changes only in isolated children with fresh PTYs."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import tempfile

FIXTURE = Path(__file__).resolve().with_suffix('.c')


def run_child(*command):
    # Closing the master during runner disposal hangs up the foreground group.
    # ZX signal handlers are image-local, so ignore teardown HUP in the child host.
    result = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            preexec_fn=lambda: signal.signal(signal.SIGHUP, signal.SIG_IGN),
                            timeout=15, text=True)
    if result.returncode or result.stdout != 'private PTY session OK\n':
        raise RuntimeError((command, result.returncode, result.stdout))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=FIXTURE.parents[5])
    parser.add_argument('--xcode', type=Path, help='Xcode codex-rs directory')
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    build = sdk / 'build'
    with tempfile.TemporaryDirectory(prefix='terminal-session-') as tmp:
        work = Path(tmp)
        source = FIXTURE
        if args.xcode:
            consumer = args.xcode.resolve(strict=True) / 'utils/pty/src/terminal.c'
            source = work / 'main.c'
            source.write_text(f'#include "{os.path.relpath(consumer, work)}"\n'
                              '#define TEST_XCODE\n'
                              f'#include "{os.path.relpath(FIXTURE, work)}"\n')
        native = work / 'native'
        image = work / 'session.zx'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', source,
                        '-o', native, '-lutil'], check=True)
        run_child(native)
        subprocess.run([build / 'ziran-compile', 'encode', source, '-o', image],
                       env=dict(os.environ, ZIRAN_ROOT=str(sdk)), check=True)
        subprocess.run([sdk / 'spec/zx-spec/build/zx01-check', image], check=True)
        run_child(build / 'ziran-run', image)
        print('PASS native and saved ZX', 'Xcode' if args.xcode else 'C99')


if __name__ == '__main__':
    main()
