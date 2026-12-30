#!/usr/bin/env python3
"""Check the machine code generator with programs that GCC and Clang compile too.

    python3 src/compiler/tests/test_machine_c.py
    python3 src/compiler/tests/test_machine_c.py --first 100 --count 200 --size 30
    python3 src/compiler/tests/test_machine_c.py --gpu    # the rules run on a GPU too

One program does every operation and compares with known results. The others are random;
tools/machine_c.c writes them as C, and every compiler, level and pass and Ziran's own code
must print the same. Failing programs stay in --keep.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import runpy
import shlex
import shutil
import subprocess
import sys
import tempfile

TOOLS = Path(__file__).resolve().parents[1] / "tools"
SOURCES = [TOOLS / name for name in ("machine_test.c", "machine_c.c", "machine_random.c")]
SOURCES += sorted((TOOLS.parent / "machine").glob("*.c")) + [TOOLS.parents[2] / "modules/elf/ziran_elf.c"]
SOURCES += [TOOLS.parent / "gpu" / name for name in ("device.c", "primitives.c")]
# What happens to the unit before it becomes C or an object file.
PASSES = (("inline", 2), ("objects",), ("loops",), ("inline", 9, "objects", "loops"),
          ("code", 0), ("code", 2), ("code", 9), ("fixed", "code", 0), ("fixed", "code", 2))
FLAGS = "-fno-strict-aliasing -fwrapv -fno-math-errno -ffp-contract=off -w".split()
# With GCC 15.2, merging variables made about one in 200 of these programs print something
# else than GCC -O0, Clang and Ziran, such as seed 10283 with size 6.
GCC_FLAGS = ["-fno-tree-coalesce-vars", "-fmax-errors=5"]
CHECKS = ["-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
          "-fno-sanitize-recover"]


def compilers():
    """GCC and Clang, or what CC names, each without and with optimization."""
    named = [shlex.split(os.environ["CC"])] if os.environ.get("CC") else [["gcc"], ["clang"]]
    found = [command for command in named if shutil.which(command[0])]
    if not found:
        sys.exit("no C compiler found")
    return [[*command, level] for command in found for level in ("-O0", "-O2")]


def build(command, source, program, fixed=False):
    flags = FLAGS + (GCC_FLAGS if "gcc" in command[0] else []) + (["-no-pie"] if fixed else [])
    done = subprocess.run([*command, *flags, source, "-o", program, "-lm"], capture_output=True, text=True)
    if done.returncode:
        sys.exit(f"{' '.join(command)} {source}\n{done.stderr[:2000]}")


def run(program):
    done = subprocess.run([program], capture_output=True, text=True, timeout=60)
    return done.returncode, done.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=10)
    parser.add_argument("--size", type=int, default=8)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--keep", type=Path)
    parser.add_argument("--gpu", action="store_true")
    options = parser.parse_args()
    ways_to_write = PASSES + ((("gpu", 0), ("gpu", 2)) if options.gpu else ())
    # Shaders that are older than the rules would write other code than the processor.
    subprocess.run([sys.executable, TOOLS / "gpu-shaders.py", "--check", "machine_items", "machine_shrink"],
                   check=True)
    with tempfile.TemporaryDirectory(prefix="machine-c-") as scratch:
        folder, commands = Path(scratch), compilers()
        tool = folder / "machine_test"
        subprocess.run(["gcc", *CHECKS, *SOURCES, "-lm", "-o", tool], check=True)

        def results(name, arguments, commands=commands):
            source = folder / f"{name}.{'o' if {'code', 'gpu'} & set(arguments) else 'c'}"
            with source.open("w") as out:
                # Vulkan drivers keep some memory when they close.
                subprocess.run([tool, *map(str, arguments)], stdout=out, check=True,
                               env=dict(os.environ, ASAN_OPTIONS=f"detect_leaks={int('gpu' not in arguments)}"))
            answers = []
            for index, command in enumerate(commands):
                program = folder / f"{name}-{index}"
                build(command, source, program, "fixed" in arguments)
                answers.append(run(program))
                program.unlink()
            return source, answers

        def random(program):
            seed, size = program
            source, answers = results(f"random{seed}", ("random", seed, size))
            ways = [" ".join(command) for command in commands]
            for number, passes in enumerate(ways_to_write):
                changed, more = results(f"random{seed}p{number}", ("random", seed, size, *passes),
                                        commands[:1])
                answers += more
                ways.append(" ".join(map(str, passes)))
                changed.unlink()
            if answers.count(answers[0]) != len(answers) or answers[0][0]:
                if options.keep:
                    options.keep.mkdir(parents=True, exist_ok=True)
                    shutil.copy(source, options.keep)
                return f"seed {seed} size {size}: " + "; ".join(f"{way} {code} {hash(text) & 0xffff:04x}"
                                                    for way, (code, text) in zip(ways, answers))
            source.unlink()
            return None

        parallel_jobs = runpy.run_path(str(TOOLS.parents[2] / "tools/compiler-cache.py"))["parallel_jobs"]
        with parallel_jobs(options.jobs) as jobs, ThreadPoolExecutor(jobs) as pool:
            operations = [("C", pool.submit(results, "operations", ("operations",)))]
            operations += [(f"{' '.join(fixed)} level {level}",
                            pool.submit(results, f"operations{level}{''.join(fixed)}",
                                        ("operations", *fixed, "code", level), commands[:1]))
                           for level in (0, 2) for fixed in ((), ("fixed",))]
            # One in five is large, because some mistakes need several loops in each other.
            programs = [(options.first + k, options.size * (4 if k % 5 == 4 else 1))
                        for k in range(options.count)]
            wrong = [text for text in pool.map(random, programs) if text]
            for name, made in operations:
                for way, (code, text) in enumerate(made.result()[1]):
                    if code or len(text.split()) != 1:
                        wrong.append(f"operations, {name} {way}: exit {code}, wrong numbers {text[:200]}")
                    checked = int(text.split()[-1], 16)
    if wrong:
        sys.exit("\n".join(wrong))
    print(f"PASS {checked} operations and {options.count} random programs, "
          f"{len(commands)} ways to compile each, {len(ways_to_write)} other ways")


if __name__ == "__main__":
    main()
