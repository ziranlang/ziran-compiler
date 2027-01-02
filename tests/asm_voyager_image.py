"""Build the ordered Linux Voyager unit directly, check it and compare with NASM."""
import hashlib
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

SDK = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(SDK / 'modules/asm/tests'))
from nasm_voyager_linux import linux_sources


def main(writer):
    root = SDK.parents[1] / 'kryon/voyager'
    sources = linux_sources(root)
    with tempfile.TemporaryDirectory(dir=SDK / 'build') as wd:
        image = Path(wd) / 'voyager.zx'
        command = [writer, '1', image, '6', *sources]
        elapsed, peak = [], []
        for run in range(6):
            start = time.perf_counter_ns()
            with subprocess.Popen(command, cwd=root) as child:
                _, status, usage = os.wait4(child.pid, 0)
                child.returncode = os.waitstatus_to_exitcode(status)
                if child.returncode:
                    raise RuntimeError(f'writer exited with {child.returncode}')
            ms = (time.perf_counter_ns() - start) / 1e6
            with image.open('rb') as data:
                digest = hashlib.file_digest(data, 'sha256').hexdigest()
            if not run:
                expected = digest
                continue
            assert digest == expected
            elapsed.append(round(ms, 2))
            peak.append(usage.ru_maxrss)
        print('Direct writer including reload, ms', elapsed, 'median', statistics.median(elapsed))
        print('Peak KiB', peak, 'median', statistics.median(peak))
        print(len(sources), 'sources,', image.stat().st_size, 'bytes, SHA256', expected, flush=True)
        subprocess.run([SDK / 'spec/zx-spec/build/zx01-check', image], check=True, timeout=30)
        subprocess.run(['bash', root / 'tests/linux-reference.sh', image], cwd=root, check=True,
                       env=dict(os.environ, ZIRAN_ROOT=str(SDK)), timeout=120)


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
