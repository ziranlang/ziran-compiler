#!/usr/bin/env python3
"""Check that the rules for x86-64 keep to what machine/spare.c says about rax, rcx and rdx.

    python3 src/compiler/tests/test_machine_places.py
    python3 src/compiler/tests/test_machine_places.py --first 100 --count 60 --size 30

Runs every kind of step that these random programs have with every place its operands may
have, see tools/machine_places.c. This takes seconds, so run it after each change of the
rules, of spare.c or of the steps that select.c makes.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from test_machine_c import SOURCES, TOOLS

OTHERS = [path for path in SOURCES if path.name not in ("machine_test.c", "machine_c.c", "spare.c")]
OPTIONS = ["-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-Wl,--wrap=machine_registers"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=40)
    parser.add_argument("--size", type=int, default=20)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ziran-places-") as folder:
        tool = Path(folder) / "machine_places"
        command = [os.environ.get("CC", "gcc"), *OPTIONS, TOOLS / "machine_places.c", *OTHERS, "-lpthread", "-lm"]
        done = subprocess.run([*command, "-o", tool], capture_output=True, text=True)
        if done.returncode:
            sys.exit(done.stderr[:2000])
        sys.exit(subprocess.run([tool, str(options.first), str(options.count), str(options.size)]).returncode)


if __name__ == "__main__":
    main()
