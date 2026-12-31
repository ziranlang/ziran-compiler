"""Run the compiler's project-option checks without a full compiler link."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    with tempfile.TemporaryDirectory() as work:
        binary = Path(work, 'typescript-options')
        subprocess.run([
            'cc', '-I..', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
            'tests/typescript_options.c', 'semantics/binding/tree_lexer.c',
            'driver/packages/packages.c', 'core/arena.c', 'core/diagnostics.c',
            'semantics/binding/interface.c', 'core/strings.c', '../platform/files.c',
            '../platform/posix/files.c', '../platform/streams.c', '-lm', '-o', binary,
        ], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=work, check=True)


if __name__ == '__main__':
    main()
