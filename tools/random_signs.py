#!/usr/bin/env python3
"""Random C functions with roots and comparisons of floats that are almost never negative.

    python3 src/compiler/tools/random_signs.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_signs.py --first 500 --count 1000 --jobs 4

machine/signs.c says which floats have no minus sign, and leaves out comparisons with zero and
the calls of sqrt that set errno. Here the floats come from squares, amounts, sums, products and
quotients, sometimes with something in between that breaks the rule. Every function runs with
zeros of both signs, infinite numbers and some that are no numbers. GCC -O0 is the reference.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import sys
import tempfile

from random_steps import ROOT, result

VALUES = ["0.0", "-0.0", "1.0", "-1.0", "0.5", "-3.25", "1e-200", "-1e-200", "1e200", "-1e200", "INFINITY",
          "-INFINITY", "NAN"]
START = f"""#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static const double values[] = {{{", ".join(VALUES)}}};
enum {{ COUNT = sizeof values / sizeof *values }};
static double square(double x) {{ return x * x; }}
static unsigned long add(unsigned long s, double x) {{
  unsigned long w;
  x = x != x ? 7 : x;
  memcpy(&w, &x, 8);
  return (s ^ w) * 0x100000001b3ul + (s >> 31) + (errno ? 5 : 0);
}}
"""


class RandomSigns:
    def __init__(self, seed, functions=30):
        self.random = random.Random(seed)
        lines = [START]
        for number in range(functions):
            lines += self.function(number)
        lines.append("int main(void) {")
        for number in range(functions):
            lines += ["  {", "    unsigned long s = 1;", "    for (int k = 0; k < COUNT * COUNT * 3; k++) {",
                      "      double a = values[k % COUNT], b = values[k / COUNT % COUNT];", "      errno = 0;",
                      f"      s = add(s, f{number}(a, b, k / 169 - 1, k * 77u << 24));", "    }",
                      f'    printf("f{number} %lx\\n", s);', "  }"]
        self.text = "\n".join([*lines, "  return 0;", "}", ""])

    def any(self):
        """A float with any sign."""
        return self.random.choice(["a", "b", "a", "b", "(a - b)", "(a + b)", "a * b", "(double)i", "-a", "(b - 1)",
                                   "a / b"])

    def free(self, deep=2):
        """A float without a sign, but not always."""
        pick = self.random
        if not deep or pick.randrange(4) == 0:
            x = self.any()
            return pick.choice([f"({x}) * ({x})", f"d{pick.randrange(2)} * d{pick.randrange(2)}", "d0 * d0", "x", "y",
                                "x", "z", "0.01", "2.0", "0.0", "sqrt(z)", "(double)c", "(double)u", "(double)(u >> 3)",
                                "(double)(i & 3)", f"(double)(float)(({x}) * ({x}))", f"fabs({x})", f"square({x})",
                                pick.choice([x, "-0.0", "-1.0", "(double)i"])])
        first, second = self.free(deep - 1), self.free(deep - 1)
        if pick.randrange(6) == 0:
            return f"(i {pick.choice(['> 0', '< 0', '== 0'])} ? {first} : {second})"
        return f"({first} {pick.choice('++++**//+*-')} {second})"

    def statement(self, deep=2):
        pick = self.random
        name, form = pick.choice("xyz"), pick.randrange(12)
        if form < 3:
            return [f"{name} = {self.free()};"]
        if form == 3:
            return [f"{name} {pick.choice(['+=', '*=', '/=', '+=', '-='])} {self.free(1)};"]
        if form == 4:
            return [f"d{pick.randrange(2)} = {self.any()};"]
        if form == 5:
            return [f"if ({self.free()} < 0) t += {pick.choice(['1', 'x', 'sqrt(y)'])};"]
        if form == 6:
            return [f"if (0 {pick.choice('>><')} {name}) {name} = {self.free()};"]
        if form == 7:
            return [f"t += {name} < 0.0 ? 3 : {self.free(1)};"]
        if form == 8 and deep:
            body = [line for _ in range(pick.randrange(1, 4)) for line in self.statement(deep - 1)]
            how = pick.choice(["for (int n = 0; n < 3; n++)", "if (i > 0)", "if (a > b)",
                               "for (int n = i; n < 2; n++)"])
            return [f"{how} {{", *(f"  {line}" for line in body), "}"]
        if form == 9:
            return [f"c = (float)({self.free(1)});"]
        return [f"t = t * 0.5 + sqrt({self.free()});"]

    def function(self, number):
        pick = self.random
        first = [pick.choice(["0", "a * a", "a", "1", "fabs(b)"]) for _ in "xyz"]
        lines = [line for _ in range(pick.randrange(2, 8)) for line in self.statement()]
        return [f"__attribute__((noinline)) static double f{number}(double a, double b, int i, unsigned u) {{",
                f"  double x = {first[0]}, y = {first[1]}, z = {first[2]}, d0 = a - b, d1 = b, t = 0;",
                "  float c = 1;",
                *(f"  {line}" for line in lines),
                f"  return t + {pick.choice(['x', 'c', 'sqrt(x)', 'sqrt(z)'])} + (y < 0 ? 100 : 0);", "}"]


def compare(compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(RandomSigns(seed, functions).text)
    # GCC 14 can turn 0.0 - (double)(i & 3) into negation even at -O0 (seed 9170338).
    # Preserve +0 for i == 0. Dividing by -0 instead changes sqrt and errno.
    reference = ["gcc", "-O0", "-frounding-math", "-ffp-contract=off", "-Wl,--no-as-needed", "-lm"]
    wanted = result(reference, source, folder / f"{seed}.gcc")
    if not wanted or wanted[0] != 0:
        return [f"seed {seed}: GCC's program gives {wanted}"]
    wrong = []
    for level in levels:
        got = result([compiler, "cc", level, "-lm"], source, folder / f"{seed}{level}")
        if not got:
            wrong.append(f"seed {seed} {level}: not compiled")
        elif got != wanted:
            names = sorted({a.split()[0] for a, b in zip(wanted[1].splitlines(), got[1].splitlines()) if a != b})
            wrong.append(f"seed {seed} {level}: status {got[0]}, other results of {' '.join(names) or 'none'}")
    for made in folder.glob(f"{seed}[.-]*"):
        made.unlink()
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--functions", type=int, default=30, help="in each program")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--levels", default="-O0,-O1,-O2")
    parser.add_argument("--print", type=int, metavar="SEED", help="only print the program of this seed")
    options = parser.parse_args()
    if options.print is not None:
        print(RandomSigns(options.print, options.functions).text, end="")
        return 0
    levels, compiler, wrong = options.levels.split(","), options.compiler.resolve(), 0
    with tempfile.TemporaryDirectory(prefix="ziran-signs-") as folder, ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.first, options.first + options.count)
        for lines in pool.map(lambda seed: compare(compiler, seed, options.functions, levels, Path(folder)), seeds):
            wrong += bool(lines)
            if lines:
                print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
