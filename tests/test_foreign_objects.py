#!/usr/bin/env python3
"""Check that machine code works together with objects that GCC and Clang made.

    python3 src/compiler/tests/test_foreign_objects.py
    python3 src/compiler/tests/test_foreign_objects.py --first 100 --count 200 --size 30 --jobs 4

frontends/c99/tests/foreign/leaves.c leaves something in the parts of registers that the
System V ABI leaves open, and uses.c must print the same as when GCC builds it.

tools/random_calls.py makes functions with random parameters and results, in another file
than their calls. The random programs of tools/machine_random.c are split instead: every
second function is in the other file. Ziran compiles one of the files and GCC or Clang the
other, and then the other way around.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from random_calls import RandomCalls
from test_machine_c import CHECKS, FLAGS, GCC_FLAGS, SOURCES

ROOT = Path(__file__).resolve().parents[3]
FOREIGN = ROOT / "src/compiler/frontends/c99/tests/foreign"
OPTIONS = ["-std=gnu11", "-w", "-fwrapv", "-fno-strict-aliasing"]
OTHERS = [name for name in ("gcc", "clang") if shutil.which(name)]
LEVELS = ["-O0", "-O1", "-O2"]


def run(*command, output=None):
    done = subprocess.run([str(part) for part in command], stdout=output or subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True, timeout=60, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
    return done.returncode, done.stdout, done.stderr


def build(*command, output=None):
    status, _, errors = run(*command, output=output)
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


def test_calls(compiler, seed, folder):
    """The functions that get or give back something else when two compilers meet."""
    random, objects = RandomCalls(seed), {}
    for name in ("caller", "callee"):
        source = folder / f"calls{seed}-{name}.c"
        source.write_text(getattr(random, name))
        ways = {f"ziran {level}": [compiler, "cc", level] for level in LEVELS}
        ways |= {f"{OTHERS[0]} -O0": [OTHERS[0], "-O0"], **{f"{other} -O2": [other, "-O2"] for other in OTHERS}}
        for way, command in ways.items():
            objects[name, way] = source.with_suffix(f".{way.replace(' ', '')}.o")
            build(*command, *OPTIONS, "-c", source, "-o", objects[name, way])
    program, wrong = folder / f"calls{seed}", []

    def lines(caller, callee):
        build(OTHERS[0], objects["caller", caller], objects["callee", callee], "-o", program)
        status, text, _ = run(program)
        return [*text.splitlines(), f"status {status}"]

    wanted = lines(*[f"{OTHERS[0]} -O0"] * 2)
    for other in OTHERS:
        for level in LEVELS:
            for pair in ((f"ziran {level}", f"{other} -O2"), (f"{other} -O2", f"ziran {level}")):
                got = lines(*pair)
                if got != wanted:
                    names = [a.split()[0] for a, b in zip(wanted, got) if a != b]
                    wrong.append(f"calls, seed {seed}: {pair[0]} calls {pair[1]}: {' '.join(names)}")
    for path in folder.glob(f"calls{seed}*"):
        if path.name == program.name or path.name.startswith(f"{program.name}-"):
            path.unlink()
    return "\n".join(wrong)


def test_random(tool, seed, size, folder):
    """The ways to build a random program from two parts that give another result."""
    made = []
    for part in (0, 1):
        source = folder / f"{seed}-{part}.c"
        with source.open("w") as out:
            build(tool, "random", seed, size, "part", part, output=out)
        others = {}
        for name in OTHERS:
            for level in ("-O0", "-O2") if name == OTHERS[0] else ("-O2",):
                others[f"{name} {level}"] = source.with_suffix(f".{name}{level}.o")
                build(name, level, *FLAGS, *(GCC_FLAGS if name == "gcc" else []), "-c", source, "-o",
                      others[f"{name} {level}"])
        ours = {}
        for level in (0, 1, 2):
            ours[f"ziran {level}"] = source.with_suffix(f".{level}.o")
            with ours[f"ziran {level}"].open("w") as out:
                build(tool, "random", seed, size, "part", part, "code", level, output=out)
        made.append((others, ours))
    (first_others, first_ours), (second_others, second_ours) = made
    pairs = [(a, b, first_ours[a], second_others[b]) for a in first_ours for b in second_others]
    pairs += [(a, b, first_others[a], second_ours[b]) for a in first_others for b in second_ours]
    program, results = folder / f"{seed}", {}
    reference = f"{OTHERS[0]} -O0"
    pairs.append((reference, reference, first_others[reference], second_others[reference]))
    for first, second, *objects in pairs:
        build(OTHERS[0], *objects, "-lm", "-o", program)
        results[f"{first} with {second}"] = run(program)[:2]
    for path in folder.glob(f"{seed}*"):
        if path.name == str(seed) or path.name.startswith(f"{seed}-"):
            path.unlink()
    wanted = results[f"{reference} with {reference}"]
    wrong = [way for way, result in results.items() if result != wanted]
    return f"seed {seed} size {size}: {', '.join(wrong)}" if wrong else None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=10)
    parser.add_argument("--size", type=int, default=12)
    parser.add_argument("--jobs", type=int, default=4)
    options = parser.parse_args()
    if not OTHERS:
        sys.exit("neither GCC nor Clang found")
    with tempfile.TemporaryDirectory(prefix="ziran-foreign-") as name:
        folder = Path(name)
        compiler = options.compiler.resolve()
        wrong = test_leaves(compiler, folder)
        tool = folder / "machine_test"
        build(OTHERS[0], *CHECKS, *SOURCES, "-lm", "-o", tool)
        seeds = range(options.first, options.first + options.count)
        with ThreadPoolExecutor(options.jobs) as pool:
            wrong += filter(None, pool.map(lambda seed: test_calls(compiler, seed, folder), seeds))
            wrong += filter(None, pool.map(lambda seed: test_random(tool, seed, options.size, folder), seeds))
    if wrong:
        sys.exit("\n".join(wrong))
    print(f"machine code works with objects of {' and '.join(OTHERS)}, also in {options.count} random programs "
          f"and {80 * options.count} random functions")


if __name__ == "__main__":
    main()
