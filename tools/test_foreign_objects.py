#!/usr/bin/env python3
"""Check that the code of ziran cc works together with objects that GCC and Clang made.

    python3 src/compiler/tools/test_foreign_objects.py
    python3 src/compiler/tools/test_foreign_objects.py --compiler build/ziran-compile

frontends/c99/tests/foreign/leaves.c leaves something in the parts of registers that the
System V ABI leaves open, and uses.c must print the same as when GCC builds it.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
FOREIGN = ROOT / "src/compiler/frontends/c99/tests/foreign"
OPTIONS = ["-std=gnu11", "-w", "-fwrapv", "-fno-strict-aliasing"]
OTHERS = [name for name in ("gcc", "clang") if shutil.which(name)]
LEVELS = ["-O0", "-O1", "-O2"]


def run(*command):
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True, timeout=60,
                          env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
    return done.returncode, done.stdout, done.stderr


def build(*command):
    status, _, errors = run(*command)
    if status:
        sys.exit(f"{' '.join(str(part) for part in command)}\n{errors[:2000]}")


def test_leaves(compiler, folder):
    """The results that differ from those of GCC."""
    program, wrong = folder / "program", []
    for other in OTHERS:
        leaves = folder / f"leaves-{other}.o"
        build(other, *OPTIONS, "-O2", "-c", FOREIGN / "leaves.c", "-o", leaves)
        build(OTHERS[0], *OPTIONS, "-O0", FOREIGN / "uses.c", leaves, "-o", program)
        wanted = run(program)
        for level in LEVELS:
            build(compiler, "cc", *OPTIONS, level, FOREIGN / "uses.c", leaves, "-o", program)
            got = run(program)
            if got != wanted:
                wrong.append(f"uses.c {level} with an object of {other}: status {got[0]}\n{got[1]}wanted\n{wanted[1]}")
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    options = parser.parse_args()
    if not OTHERS:
        sys.exit("neither GCC nor Clang found")
    with tempfile.TemporaryDirectory(prefix="ziran-foreign-") as folder:
        wrong = test_leaves(options.compiler.resolve(), Path(folder))
    if wrong:
        sys.exit("\n".join(wrong))
    print(f"ziran cc works with objects of {' and '.join(OTHERS)}")


if __name__ == "__main__":
    main()
