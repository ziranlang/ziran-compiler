#!/usr/bin/env python3
"""Check tools/machine_c.c: units become C that GCC and Clang agree about.

    python3 src/compiler/tools/test_machine_c.py
    python3 src/compiler/tools/test_machine_c.py --first 100 --count 200 --size 30

One program does every operation and compares with known results. The others are random;
every compiler and level must print the same for each. Failing programs stay in --keep.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

TOOLS = Path(__file__).resolve().parent
SOURCES = [TOOLS / name for name in ("machine_test.c", "machine_c.c", "machine_random.c")]
SOURCES += [TOOLS.parent / "machine/unit.c"]
FLAGS = "-fno-strict-aliasing -fwrapv -fno-math-errno -ffp-contract=off -w -fmax-errors=5".split()
CHECKS = ["-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
          "-fno-sanitize-recover"]


def compilers():
    """GCC and Clang, or what CC names, each without and with optimization."""
    named = [shlex.split(os.environ["CC"])] if os.environ.get("CC") else [["gcc"], ["clang"]]
    found = [command for command in named if shutil.which(command[0])]
    if not found:
        sys.exit("no C compiler found")
    return [[*command, level] for command in found for level in ("-O0", "-O2")]


def build(command, source, program):
    flags = [flag for flag in FLAGS if "clang" not in command[0] or not flag.startswith("-fmax")]
    done = subprocess.run([*command, *flags, source, "-o", program, "-lm"], capture_output=True, text=True)
    if done.returncode:
        sys.exit(f"{' '.join(command)} {source}\n{done.stderr[:2000]}")


def run(program):
    done = subprocess.run([program], capture_output=True, text=True, timeout=60)
    return done.returncode, done.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=12)
    parser.add_argument("--size", type=int, default=10)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--keep", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="machine-c-") as scratch:
        folder, commands = Path(scratch), compilers()
        tool = folder / "machine_test"
        subprocess.run(["gcc", *CHECKS, *SOURCES, "-lm", "-o", tool], check=True)

        def results(name, arguments):
            source = folder / f"{name}.c"
            with source.open("w") as out:
                subprocess.run([tool, *map(str, arguments)], stdout=out, check=True)
            answers = []
            for index, command in enumerate(commands):
                program = folder / f"{name}-{index}"
                build(command, source, program)
                answers.append(run(program))
                program.unlink()
            return source, answers

        def random(seed):
            source, answers = results(f"random{seed}", ("random", seed, options.size))
            if answers.count(answers[0]) != len(answers) or answers[0][0]:
                if options.keep:
                    options.keep.mkdir(parents=True, exist_ok=True)
                    shutil.copy(source, options.keep)
                return f"seed {seed}: " + "; ".join(f"{' '.join(command)} {code} {hash(text) & 0xffff:04x}"
                                                    for command, (code, text) in zip(commands, answers))
            source.unlink()
            return None

        with ThreadPoolExecutor(options.jobs) as pool:
            operations = pool.submit(results, "operations", ("operations",))
            seeds = range(options.first, options.first + options.count)
            wrong = [text for text in pool.map(random, seeds) if text]
            for command, (code, text) in zip(commands, operations.result()[1]):
                if code or len(text.split()) != 1:
                    wrong.append(f"operations, {' '.join(command)}: exit {code}, wrong numbers {text[:200]}")
                checked = int(text.split()[-1], 16)
    if wrong:
        sys.exit("\n".join(wrong))
    print(f"PASS {checked} operations and {options.count} random programs, "
          f"{len(commands)} ways to compile each")


if __name__ == "__main__":
    main()
