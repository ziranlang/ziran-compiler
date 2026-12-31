#!/usr/bin/env python3
"""Random C functions with loops whose int counters go to the ends of their range and beyond.

    python3 src/compiler/tools/random_counters.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_counters.py --first 500 --count 1000 --jobs 4

machine/ranges.c takes the sign extension of a counter away and moves the number in p[i + 1]
into the address, if it finds that the counter is never negative and the sum never wraps. A
limit that is wrong by one, or a sum that is used after its counter went on, shows it here.
machine/items.c puts a second copy of the end of a loop in front of it. So there are also turns
that end early, and tests directly in front of a loop.
Every function gets pairs of numbers, among them the least and the greatest, and prints its
own line for each. -fwrapv defines the overflow. GCC -O0 is the reference.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import sys
import tempfile

from random_steps import ROOT, result

GIVEN = [0, 1, 5, 40, -1, -7, 2147483647, 2147483646, -2147483648, 1073741823]
NUMBERS = [0, 1, 2, 5, 16, 100, 65535, -1, -3, 2147483647, 2147483646, 2147483640, 1073741824, -2147483648, -2147483647]
ADDED = [1, 2, 3, 4, 8, 15, 16, 64, 1000, -1, -2, -15, 2147483647, 1073741824]
STEPS = ["+= 1", "+= 1", "+= 1", "-= 1", "-= 1", "+= 2", "-= 3", "+= 7", "+= 1073741824"]
TESTS = ["<", "<", "<", ">", ">=", "<=", "!="]


def constant(number):
    return f"({number + 1} - 1)" if number == -2147483648 else f"({number})"


class RandomCounters:
    def __init__(self, seed, functions=24):
        self.random = random.Random(seed)
        self.lines = ["#include <stdio.h>", "static int buffer[4096];"]
        for number in range(functions):
            self.function(number)
        given = ", ".join(constant(value) for value in GIVEN)
        self.lines += ["int main(void) {", "  for (int i = 0; i < 4096; i++) buffer[i] = i * 77 - 9000;",
                       f"  static const int given[] = {{{given}}};",
                       f"  for (int a = 0; a < {len(GIVEN)}; a++) for (int b = 0; b < {len(GIVEN)}; b++) {{"]
        self.lines += [f'    printf("f{number} %d %d %lx\\n", given[a], given[b], f{number}(given[a], given[b]));'
                       for number in range(functions)]
        self.text = "\n".join([*self.lines, "  }", "  return 0;", "}", ""])

    def one_in(self, count):
        return self.random.randrange(count) == 0

    def name(self, letter):
        self.names += 1
        return f"{letter}{self.names}"

    def put(self, depth, text):
        self.lines.append("  " * depth + text)

    def value(self, names):
        return self.random.choice(names) if names and self.one_in(3) else constant(self.random.choice(NUMBERS))

    def sum(self, names, deeper=2):
        """An int that comes from one of NAMES."""
        pick, name = self.random, self.random.choice(names)
        inner = name if not deeper or pick.randrange(5) < 3 else f"({self.sum(names, deeper - 1)})"
        by, count = constant(pick.choice(ADDED)), pick.randrange(32)
        by_more = constant(pick.choice([1, 2, 3, 7, 8, 10, 16, 1000, -3]))
        return pick.choice([
            f"{inner} + {by}", f"{inner} - {by}", f"{inner} * {by}", f"{inner} * 4 + {count % 4}",
            f"(int)((unsigned){inner} << {count})", f"{inner} >> {count}", f"(int)((unsigned){inner} >> {count})",
            f"{inner} & {by}", f"{inner} | {by}", f"{inner} ^ {by}", f"{inner} % {by_more}", f"{inner} / {by_more}",
            f"(int)(signed char)({inner})", f"({inner} < {name} ? {inner} : {name})"])

    def use(self, names, depth):
        text = self.random.choice(names) if self.one_in(5) else self.sum(names)
        whole = self.random.choice([f"(long)({text})", f"(unsigned)({text})", f"(long)({text}) * 4",
                                    f"buffer[(long)({text}) & 4095]", f"(unsigned long)(long)({text}) >> 32"])
        self.put(depth, f"s = s * 31 + (unsigned long)({whole});")

    def statement(self, counter, names, depth, deeper):
        pick = self.random
        kind = pick.randrange(20)
        if kind < 5 and deeper:
            self.loop(names, depth, deeper - 1)
        elif kind < 8:
            self.put(depth, f"if ({counter} {pick.choice(TESTS)} {self.value(names)}) {{")
            self.use(names, depth + 1)
            if self.one_in(3):
                self.put(depth + 1, "continue;")
            self.put(depth, "}")
        elif kind < 10:
            self.put(depth, f"{counter} = {self.sum(names)};")
        elif kind < 14:
            # The counter goes on before the sum is used.
            name, by = self.name("t"), constant(pick.choice([1, 2, 3, -1, -2, 15]))
            text = pick.choice([f"{counter} + {by}", f"{counter} * 4", f"{counter} * 4 + 3", self.sum(names)])
            self.put(depth, f"int {name} = {text};")
            self.put(depth, pick.choice([f"{counter} += 1;", f"{counter} -= 1;", f"if (s & 1) {counter} += 1;", ";"]))
            self.use([name], depth)
            self.put(depth, f"s += buffer[(long){name} & 4095];")
        else:
            self.use(names, depth)

    def loop(self, names, depth, deeper):
        pick, counter, turns = self.random, self.name("i"), self.name("n")
        step, bound = f"{counter} {pick.choice(STEPS)}", self.value([*names, "x", "y"])
        test = f"{counter} {pick.choice(TESTS)} {bound}"
        if self.one_in(7):
            test = f"(unsigned){counter} < (unsigned){bound}"
        kind = pick.choice(["for", "for", "for", "while", "do"])
        self.put(depth, f"int {counter} = {self.value(names)}, {turns} = 0;")
        before, only_if = f"if ({counter} {pick.choice(TESTS)} {self.value([*names, 'x', 'y'])})", self.one_in(3)
        if only_if:
            self.put(depth, f"{before} {{")
        elif self.one_in(8):
            self.put(depth, f"{before} return s;")
        self.put(depth, {"for": f"for (; {test}; {step}) {{", "while": f"while ({test}) {{", "do": "do {"}[kind])
        self.put(depth + 1, f"if (++{turns} > {pick.choice([3, 9, 20])}) break;")
        for _ in range(pick.randrange(1, 4)):
            self.statement(counter, [*names, counter], depth + 1, deeper)
        if kind != "for":
            self.put(depth + 1, f"{step};")
        self.put(depth, f"}} while ({test});" if kind == "do" else "}")
        if only_if:
            self.put(depth, "}")
        self.use([*names, counter], depth)

    def function(self, number):
        self.names = 0
        self.put(0, f"__attribute__((noinline)) unsigned long f{number}(int x, int y) {{")
        self.put(1, "unsigned long s = 7;")
        for _ in range(self.random.randrange(1, 4)):
            self.loop(["x"] if self.one_in(3) else [], 1, 2)
        self.put(1, "return s;")
        self.put(0, "}")


def compare(compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(RandomCounters(seed, functions).text)
    wanted = result(["gcc", "-O0"], source, folder / f"{seed}.gcc")
    if not wanted or wanted[0] != 0:
        return [f"seed {seed}: GCC's program gives {wanted}"]
    wrong = []
    for level in levels:
        got = result([compiler, "cc", level], source, folder / f"{seed}{level}")
        if not got:
            wrong.append(f"seed {seed} {level}: not compiled")
        elif got != wanted:
            pairs = [pair for pair in zip(wanted[1].splitlines(), got[1].splitlines()) if pair[0] != pair[1]]
            first = f", first {pairs[0][0]!r}, not {pairs[0][1]!r}" if pairs else ""
            wrong.append(f"seed {seed} {level}: status {got[0]}, {len(pairs)} other lines{first}")
    for made in folder.glob(f"{seed}[.-]*"):
        made.unlink()
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--functions", type=int, default=24, help="in each program")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--levels", default="-O0,-O1,-O2")
    parser.add_argument("--print", type=int, metavar="SEED", help="only print the program of this seed")
    options = parser.parse_args()
    if options.print is not None:
        print(RandomCounters(options.print, options.functions).text, end="")
        return 0
    levels, compiler, wrong = options.levels.split(","), options.compiler.resolve(), 0
    with tempfile.TemporaryDirectory(prefix="ziran-counters-") as folder, ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.first, options.first + options.count)
        for lines in pool.map(lambda seed: compare(compiler, seed, options.functions, levels, Path(folder)), seeds):
            wrong += bool(lines)
            if lines:
                print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
