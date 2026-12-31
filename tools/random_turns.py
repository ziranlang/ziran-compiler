#!/usr/bin/env python3
"""Random C functions with small loops in loops whose turns are all known.

    python3 src/compiler/tools/random_turns.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_turns.py --first 500 --count 1000 --jobs 4

machine/expand.c writes out such loops, machine/fold.c then removes stores that others replace,
and machine/pairs.c calculates two floats at once, also two divisions or square roots, in a new
order. The loops here count up and down, begin and end where the outer one is, and hand numbers
and floats from turn to turn. Bodies are in a local array or behind pointers that often mean the
same place. Every function prints what it leaves in memory. GCC -O0 is the reference.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import sys
import tempfile

from random_steps import ROOT, result

FIELDS = ["x", "y", "z", "vx", "vy", "vz", "mass"]
HEAD = """#include <math.h>
#include <stdio.h>
#include <string.h>
typedef struct { double x, y, z, vx, vy, vz, mass; long n; } Body;
static Body first[12], second[12];
static unsigned long total;
static void note(double value) {
  unsigned long bits = 0;
  if (value == value) memcpy(&bits, &value, 8);
  total = (total ^ bits) * 0x100000001b3ul + (total >> 29);
}
static void fill(void) {
  for (int i = 0; i < 24; i++) {
    Body *b = i < 12 ? first + i : second + i - 12;
    *b = (Body){i * 3.1 + 1, i * 1.7 - 2, i * 0.9 - 5, 0.01 * i, 0.02, -0.01 * i, 1.0 / (i + 1), i * 7 % 5};
  }
}
static void check(int number, double value) {
  total = number;
  note(value);
  for (int i = 0; i < 24; i++) {
    const Body *b = i < 12 ? first + i : second + i - 12;
    note(b->x); note(b->y); note(b->z); note(b->vx); note(b->vy); note(b->vz); note(b->mass); note(b->n);
  }
  printf("f%d %lx\\n", number, total);
}
"""


class RandomTurns:
    def __init__(self, seed, functions=24):
        self.random = random.Random(seed)
        lines = [HEAD]
        for number in range(functions):
            lines += self.function(number)
        lines.append("int main(void) {")
        for number in range(functions):
            for other in ("second", "first", "first + 1"):
                lines.append(f"  fill(); check({number}, f{number}(first, {other}, {self.random.randrange(1, 4)}));")
        self.text = "\n".join([*lines, "  return 0;", "}", ""])

    def loop(self, name, outer):
        """The head of a loop over NAME, with a few turns within 0 to 5."""
        pick = self.random
        low, high = sorted((pick.randrange(6), pick.randrange(6)))
        if outer and pick.randrange(3):
            low = f"{outer} + 1" if pick.randrange(2) else "0"
            high = pick.choice(["5", "4", outer]) if low == "0" else pick.choice(["5", "5", "4"])
        form = pick.randrange(8)
        if form == 0 and not outer:
            return f"for (int {name} = {high}; {name}-- > {low};)"
        if form == 1:
            return f"for (int {name} = {low}; {name} <= {high}; {name}++)"
        if form == 2:
            return f"for (int {name} = {low}; {name} < {high}; {name} += 2)"
        if form == 3:
            return f"for (unsigned {name} = {low}; {name} < (unsigned){high}; ++{name})"
        return f"for (int {name} = {low}; {name} < {high}; {name}++)"

    def place(self):
        return self.random.choice(["a->", "a->", "b->", "b->", "p[1].", "q[2]."])

    def value(self, depth=2):
        pick = self.random
        form = pick.randrange(9 if depth else 4)
        if form < 2:
            return pick.choice(["dx", "dy", "dz", "s", "t"])
        if form == 2:
            return self.place() + pick.choice(FIELDS)
        if form == 3:
            return pick.choice(["0.5", "0.001", "2.0", "1.0", "-0.25", "i", "j"])
        if form == 8:
            return f"{self.value(depth - 1)} / (0.75 + {self.square()})"
        return f"({self.value(depth - 1)} {pick.choice('+-**')} {self.value(depth - 1)})"

    def square(self):
        name = self.random.choice(["dx", "dy", "dz"])
        return self.random.choice([f"{name} * {name}", "dx * dx + dy * dy", "dx * dx + dy * dy + dz * dz"])

    def statements(self):
        pick = self.random
        lines, scale = [], pick.choice(["s", "0.001", "t"])
        difference = pick.choice("-+")
        lines.append(f"double dx = a->x {difference} b->x, dy = a->y {difference} b->y, dz = a->z - b->z;")
        for _ in range(pick.randrange(1, 5)):
            form = pick.randrange(12)
            if form < 3:
                lines.append(f"s = {self.value(1)} / ({self.square()} + 0.01);")
                scale = "s"
            elif form == 3:
                lines.append(f"t = sqrt({self.square()} + 0.5);")
                scale = "t"
            elif form < 7:
                place, sign, factor = self.place(), pick.choice("+-"), self.place() + "mass"
                names = pick.choice([("vx", "vy", "vz"), ("vx", "vy"), ("x", "y"), ("vy", "vz", "vx"), ("y", "x", "z")])
                differences = ["dx", "dy", "dz"] if pick.randrange(4) else ["dy", "dx", "dy"]
                lines += [f"{place}{name} {sign}= {d} * {factor} * {scale};" for name, d in zip(names, differences)]
            elif form == 7:
                lines += ["double old = s;", "s = t;", "t = old;"] if "double old = s;" not in lines else []
            elif form == 8:
                lines.append(f"{pick.choice(['a', 'b'])}->n += {pick.choice(['i', 'j', 'i * 3 + j', 'k', 'b->n'])};")
            elif form == 9:
                lines.append(f"sum += {self.value(1)};")
            elif form == 10:
                lines.append(f"if ({pick.choice(['i != 2', 'j & 1', 'i == j', 'dx > dy'])}) {self.place()}{pick.choice(FIELDS)} = {self.value()};")
            else:
                lines.append(f"{self.place()}{pick.choice(FIELDS)} = {self.value()};")
        return lines

    def nest(self):
        pick = self.random
        between = pick.choice(["", "", "", "k = k * 3 + i; ", "a->x += 0.5; ", "s = a->vx; "])
        after = pick.choice(["", "", "", " a->vy = t;", " last = i;"])
        inner = self.loop("j", "i")
        lines = [f"    {self.loop('i', None)} {{", f"      Body *a = {pick.choice(['p', 'p', 'q'])} + i; {between}"]
        body = [f"        Body *b = {pick.choice(['p', 'p', 'q'])} + j;", *(f"        {line}" for line in self.statements())]
        lines += [f"      {inner} {{", *body, "      }", f"     {after}", "    }"]
        if pick.randrange(3) == 0:
            lines += [f"    {self.loop('i', None)} {{",
                      "      p[i].x += 0.001 * p[i].vx; p[i].y += 0.001 * p[i].vy; p[i].z += 0.001 * p[i].vz;", "    }"]
        return lines

    def function(self, number):
        pick = self.random
        is_local = pick.randrange(2)
        lines = [f"__attribute__((noinline)) static double f{number}(Body *p, Body *q, int turns) {{",
                 "  double s = 0.125, t = 3, sum = 0;", "  int last = 1;", "  long k = 1;"]
        if is_local:
            lines += ["  Body here[6], *given = p;", "  for (int i = 0; i < 6; i++) here[i] = p[i];", "  p = here;"]
        lines.append(f"  for (int step = 0; step < {pick.choice(['turns', '3', '1'])}; step++) {{")
        for _ in range(pick.choice([1, 1, 2])):
            lines += self.nest()
        lines.append("  }")
        if is_local:
            lines.append("  for (int i = 0; i < 6; i++) given[i] = here[i];")
        return [*lines, "  return s + t * 3 + sum * 5 + last + k;", "}"]


def compare(make, compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(make(seed, functions).text)
    wanted = result(["gcc", "-O0", "-ffp-contract=off", "-Wl,--no-as-needed", "-lm"], source, folder / f"{seed}.gcc")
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


def main(make=RandomTurns, about=__doc__):
    parser = argparse.ArgumentParser(description=about, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--functions", type=int, default=24, help="in each program")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--levels", default="-O1,-O2")
    parser.add_argument("--print", type=int, metavar="SEED", help="only print the program of this seed")
    options = parser.parse_args()
    if options.print is not None:
        print(make(options.print, options.functions).text, end="")
        return 0
    levels, compiler, wrong = options.levels.split(","), options.compiler.resolve(), 0
    with tempfile.TemporaryDirectory(prefix="ziran-turns-") as folder, ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.first, options.first + options.count)
        for lines in pool.map(lambda seed: compare(make, compiler, seed, options.functions, levels, Path(folder)), seeds):
            wrong += bool(lines)
            if lines:
                print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
