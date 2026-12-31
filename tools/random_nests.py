#!/usr/bin/env python3
"""Random C functions with loops in loops over arrays that may overlap.

    python3 src/compiler/tools/random_nests.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_nests.py --first 500 --count 1000 --jobs 4

machine/rows.c does two turns of the outermost of three loops at once, machine/jam.c several turns
of the loop in it side by side and machine/vectors.c several turns of the inner one. All change the order of loads and stores, and the first one
keeps in registers what the program writes to memory. An overlap that they miss, a sum in
another order, or a last turn too many or too few, shows it here.
Every function runs with several numbers of turns, from none on, and with its arrays apart,
in the same place, and a few elements or a row from each other. It prints a sum of all bytes
of the arrays for each. The floats differ so much in size that every order of a sum gives
something else. GCC -O0 is the reference.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import re
import sys
import tempfile

from random_steps import ROOT, result

ROW = 24
HEAD = """#include <stdio.h>
#include <string.h>
enum { ROW = %d, SIZE = 6000 };
static double real[SIZE], reals[3][ROW + 8][ROW];
static float small[SIZE], smalls[3][ROW + 8][ROW];
static int whole[SIZE], wholes[3][ROW + 8][ROW];
static long wide[SIZE], wides[3][ROW + 8][ROW];
static unsigned long total;
static void note(const void *data, unsigned long size) {
  const unsigned *words = data;
  for (unsigned long i = 0; i < size / 4; i++) total = (total ^ words[i]) * 0x100000001b3ul + (total >> 29);
}
static double value(int i) {
  static const double sizes[] = {1, 1e-3, 4096, 1e7, 1e-9, 0.1, 3, 1e12};
  return (i * 7919 %% 201 - 100) * sizes[i * 31 %% 8] / 64;
}
#define FILL(name, type) for (int i = 0; i < (int)(sizeof name / sizeof(type)); i++) ((type *)name)[i] = (type)value(i)
#define COUNT(name, type) for (int i = 0; i < (int)(sizeof name / sizeof(type)); i++) ((type *)name)[i] = i * 7919 %% 2001 - 1000
#define NOTE(name, type) for (int i = 0; i < (int)(sizeof name / sizeof(type)); i++) \\
  if (((type *)name)[i] != ((type *)name)[i]) ((type *)name)[i] = 0
static void begin(void) {
  FILL(real, double); FILL(reals, double); FILL(small, float); FILL(smalls, float);
  COUNT(whole, int); COUNT(wholes, int); COUNT(wide, long); COUNT(wides, long);
}
static void end(const char *name, int place, int n, int m) {
  NOTE(real, double); NOTE(reals, double); NOTE(small, float); NOTE(smalls, float);
  total = 0;
  note(real, sizeof real); note(reals, sizeof reals); note(small, sizeof small); note(smalls, sizeof smalls);
  note(whole, sizeof whole); note(wholes, sizeof wholes); note(wide, sizeof wide); note(wides, sizeof wides);
  printf("%%s %%d %%d %%d %%lx\\n", name, place, n, m, total);
}
""" % ROW
ARRAYS = {"double": ("real", "reals"), "float": ("small", "smalls"), "int": ("whole", "wholes"), "long": ("wide", "wides")}
# Where the three arrays begin: apart, together, or close to each other.
PLACES = [(800, 2400, 4000), (1000, 1000, 2600), (1000, 2600, 1000), (1000, 1001, 2600), (1001, 1000, 2600),
          (1000, 1000 + ROW, 2600), (1000 + ROW, 1000, 2600), (1000, 1002, 998), (1000, 1000, 1000),
          (1000, 1014, 1300), (1000, 1300, 1600)]
TURNS = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 15, 16, 17, 18, 20]


class RandomNests:
    def __init__(self, seed, functions=24):
        self.random = random.Random(seed)
        self.lines = [HEAD]
        calls = []
        for number in range(functions):
            self.function(number)
            pairs = {(self.random.choice(TURNS), self.random.choice(TURNS)) for _ in range(6)} | {(9, 20), (4, 17)}
            begin = ", ".join(f"{ARRAYS[self.type][0]} + places[k][{i}]" for i in range(3))
            calls += ["  {", f"    static const int turns[][2] = {{{', '.join(f'{{{n}, {m}}}' for n, m in sorted(pairs))}}};",
                      f"    for (int k = 0; k < {len(PLACES)}; k++) for (int t = 0; t < {len(pairs)}; t++) {{",
                      "      begin();",
                      f"      f{number}({begin}, turns[t][0], turns[t][1], {self.random.randrange(4)}, {self.random.choice(['ROW', 'ROW', 'ROW', '17', '9'])});",
                      f'      end("f{number}", k, turns[t][0], turns[t][1]);', "    }", "  }"]
        places = ", ".join("{%d, %d, %d}" % place for place in PLACES)
        self.text = "\n".join([*self.lines, "int main(void) {", f"  static const int places[][3] = {{{places}}};",
                               *calls, "  return 0;", "}", ""])

    def one_in(self, count):
        return self.random.randrange(count) == 0

    def put(self, depth, text):
        self.lines.append("  " * depth + text)

    def index(self, inside):
        """A place in an array, from the counters that there are."""
        pick, k, j = self.random, "k", "j" if inside else "p"
        i = "i" if self.around else "p"
        row = pick.choice(["ROW", "ROW", "w", "w"])
        more = pick.choice(["", "", "", " + 1", " + p", " - 1", " + 2"])
        forms = [f"{k} * {row} + {j}", f"{k} * {row} + {j}", f"{j} * {row} + {k}", f"{i} * {row} + {j}",
                 f"{i} * {row} + {j}", f"{i} * {row} + {k}", f"{j}", f"{j}", f"{k}", f"{i}"]
        rare = [f"(n - 1 - {k}) * {row} + {j}", f"{row} - 1 - {j}", f"2 * {j} + {k}", f"{j} * p + {k}",
                f"({k} + 1) * {row} + {j}", f"({k} - 1) * {row} + {j}", f"{k} + {j}"]
        text = pick.choice(rare if self.one_in(5) else forms) + more
        if "-" in text:  # An unsigned index below zero would be far outside.
            return re.sub(r"\b[kj]\b", r"(int)\g<0>", text)
        return pick.choice([f"(long)({text})", f"(unsigned)({text})"]) if self.one_in(12) else text

    def place(self, inside):
        """An element of one of the arrays."""
        pick, kind = self.random, self.random.randrange(10)
        k, j, i = "k", "j" if inside else "p", "i" if self.around else "p"
        if kind < 3:
            name = f"{ARRAYS[self.type][1]}[{pick.randrange(3)}]"
            return pick.choice([f"{name}[{k}][{j}]", f"{name}[{i}][{j}]", f"{name}[{j}][{k}]", f"{name}[{i}][{k}]",
                                f"{name}[{k} + 1][{j}]", f"{name}[{i}][{j} + 1]"])
        if kind < 5 and self.has_row:
            return f"row[{j}{pick.choice(['', '', ' + 1'])}]"
        return f"{pick.choice('abc')}[{self.index(inside)}]"

    def value(self, inside, deeper=1):
        pick = self.random
        kind = pick.randrange(12)
        if kind < 2 and self.names:
            return pick.choice(self.names)
        if kind == 2:
            return pick.choice(["2", "3", "k", "p", "1"]) if self.type in ("int", "long") else \
                pick.choice(["0.5f", "-1.25f", "k", "3", "p"])
        if kind < 7 and deeper:
            return f"({self.value(inside, deeper - 1)} {pick.choice('+-**')} {self.value(inside, deeper - 1)})"
        return self.place(inside)

    def product(self, inside):
        factor = self.random.choice(self.names) if self.names and not self.one_in(3) else self.value(inside, 0)
        return f"{factor} * {self.place(inside)}" if not self.one_in(5) else self.value(inside)

    def same_place(self):
        """An element that does not depend on k."""
        pick = self.random
        i, more = "i" if self.around else pick.choice("01p"), pick.choice(["", "", "", " + 1", " + p"])
        return pick.choice([f"{ARRAYS[self.type][1]}[{pick.randrange(3)}][{i}][j]",
                            f"{pick.choice('abc')}[{i} * {pick.choice(['ROW', 'w'])} + j{more}]",
                            f"{pick.choice('abc')}[j{more}]"])

    def own_place(self):
        """An element that does not depend on j, one for each k."""
        pick = self.random
        i, more = "i" if self.around else pick.choice("01p"), pick.choice(["", "", "", " + 1", " + p"])
        return pick.choice([f"{ARRAYS[self.type][1]}[{pick.randrange(3)}][{i}][k{more}]",
                            f"{pick.choice('abc')}[{i} * {pick.choice(['ROW', 'w'])} + k{more}]",
                            f"{pick.choice('abc')}[k{more}]", f"{pick.choice('abc')}[k * {pick.choice(['ROW', '2', 'w'])}{more}]"])

    def own_sums(self, depth):
        """What the inner loop adds up in memory."""
        pick = self.random
        places = [self.own_place() for _ in range(pick.choice([1, 1, 1, 2]))]
        for place in places:
            self.put(depth, f"{place} {pick.choice(['+=', '+=', '-='])} {self.product(True)};")
        if self.one_in(4):
            place = pick.choice(places)
            self.put(depth, pick.choice([f"{place} *= {self.value(False, 0)};", f"{place} = {self.value(True)};",
                                         f"{self.place(True)} += {place};"]))

    def column(self):
        """What a product of matrices adds up: each turn of the outer loop goes down one column."""
        pick = self.random
        factor = pick.choice([f"{ARRAYS[self.type][1]}[{pick.randrange(3)}][{'i' if self.around else 'p'}][j]", "a[j]",
                              *self.names, self.value(True, 0)])
        return f"{factor} * {pick.choice([f'{ARRAYS[self.type][1]}[{pick.randrange(3)}][j][k]', 'b[j * ROW + k]', 'c[j + k]'])}"

    def row_of(self, counter):
        """A row of its own for each turn of the outermost loop."""
        pick = self.random
        more = pick.choice(["", "", "", " + 1"])
        return pick.choice([f"{ARRAYS[self.type][1]}[{pick.randrange(3)}][i][{counter}{more}]",
                            f"{pick.choice('abc')}[i * {pick.choice(['ROW', 'w'])} + {counter}{more}]",
                            f"{pick.choice('abc')}[(i + 1) * w + {counter}]"])

    def around_rows(self, depth):
        """What a loop does with a row, in front of the two loops that add to it or behind them."""
        pick = self.random
        kind, count = pick.randrange(6), pick.choice(["m", "ROW", "n + 1"])
        if kind < 2:
            self.put(depth, f"for (int z = 0; z < {count}; z++) {self.row_of('z')} = {pick.choice(['0', '0', 'z', 'i + 1'])};")
        elif kind == 2:
            self.put(depth, f"for (int z = {pick.choice('01')}; z < {count}; z++) {self.row_of('z')} *= {pick.choice(['2', '0.5f'])};")
        elif kind == 3:
            self.put(depth, f"{self.row_of(pick.choice('01'))} {pick.choice(['=', '+='])} {self.row_of(pick.choice('23'))};")
        elif kind == 4:
            self.put(depth, f"{self.row_of(pick.choice('01'))} = i + 1 < {self.rows_end};")

    def usual_inner(self, depth):
        pick = self.random
        if self.rows:
            shared = pick.choice([f"{ARRAYS[self.type][1]}[{pick.randrange(3)}][k][j]", "b[k * ROW + j]", "b[k * w + j]",
                                  "c[k * ROW + j + 1]", "a[k * w + j]", "b[j]", "c[k + j]"])
            factor = pick.choice([*self.names, *self.names, self.row_of("k"), "0.5f", "a[k]"])
            self.put(depth, f"{self.rows} {pick.choice(['+=', '+=', '-='])} {factor} * {shared};")
            if self.one_in(5):
                self.put(depth, f"{self.row_of('j')} {pick.choice(['+=', '='])} {factor} * {shared};")
            return
        if self.one_in(4):
            self.own_sums(depth)
            return
        if self.sums and self.one_in(2):
            product = self.column() if self.columns else self.product(True)
            self.put(depth, f"{pick.choice(self.sums)} {pick.choice(['+=', '+=', '-='])} {product};")
            return
        place, product = self.same_place(), self.product(True)
        self.put(depth, pick.choice([f"{place} += {product};", f"{place} -= {product};",
                                     f"{place} = {place} * {self.value(False, 0)} + {product};"]))
        if self.sums and self.one_in(2):  # It reads what it has just written.
            self.put(depth, f"{pick.choice(self.sums)} += {pick.choice([place, f'{place} * {self.value(True, 0)}'])};")
        if self.one_in(8):
            self.put(depth, f"{place} = {place} + {self.value(True, 0)};")

    def inner(self, depth):
        kind = self.random.randrange(10)
        if self.usual:
            self.usual_inner(depth)
        elif kind < 5:
            self.put(depth, f"{self.place(True)} {self.random.choice(['+=', '+=', '+=', '-=', '*='])} {self.product(True)};")
        elif kind < 8 and self.sums:
            self.put(depth, f"{self.random.choice(self.sums)} += {self.product(True)};")
        elif kind == 8:
            self.put(depth, f"{self.place(True)} = {self.value(True, 2)};")
        else:
            place = self.place(True)
            self.put(depth, f"{place} = {place} {self.random.choice('+-')} {self.product(True)};")

    def loop(self, depth, counter, bound, kind):
        """Opens a loop and returns what closes it."""
        first = self.random.choice(["0", "0", "0", "0", "1", "p", "2"])
        word = self.random.choice(["int", "int", "int", "long", "unsigned"])
        test = f"{counter} < ({word}){bound}"
        if kind == "do":
            self.put(depth, f"{word} {counter} = {first};")
            self.put(depth, "do {")
            return f"{counter}++;", f"}} while ({test});"
        self.put(depth, f"for ({word} {counter} = {first}; {test}; {counter}++) {{")
        return "", "}"

    def function(self, number):
        pick = self.random
        self.type = pick.choice(["double", "double", "double", "float", "float", "int", "long"])
        self.around, self.has_row, self.names, self.sums = self.one_in(3), False, [], []
        # What programs do most often: sums, and rows that are added to one row.
        self.usual = pick.randrange(4) > 0
        self.columns = self.usual and self.one_in(4)
        self.rows = self.row_of("j") if self.around and self.usual and not self.columns and self.one_in(2) else ""
        t, fixed = self.type, self.one_in(2 if self.columns else 4)
        row = pick.choice(["int", "int", "long"])
        self.put(0, f"__attribute__((noinline)) void f{number}({t} *a, {t} *b, {t} *c, int n, int m, int p, {row} w) {{")
        self.put(1, f"{t} last = 1;")
        carried = self.one_in(30 if self.usual else 8)
        if carried:
            self.put(1, f"{t} all = 2;")
        depth = 1
        if self.around:
            self.rows_end = pick.choice(["3", "4", "5", "p + 1", "n"])
            self.put(1, f"for (int i = {pick.choice('0001')}; i < {self.rows_end}; i++) {{")
            depth = 2
            if self.rows and self.one_in(2):
                self.around_rows(depth)
        more, close = self.loop(depth, "k", pick.choice(["4", "9", "18"]) if fixed else "n", pick.choice(["for"] * 5 + ["do"]))
        for sums in range(pick.choice([1, 2] if self.columns else [0, 0, 1, 1, 2])):
            self.put(depth + 1, f"{t} s{sums} = {pick.choice(['0', '0', '1', self.place(False)])};")
        if self.one_in(3):
            pointer = pick.choice([f"a + k * {pick.choice(['ROW', 'w'])}", "b + k", "c + k * ROW", f"{ARRAYS[t][1]}[1][k]"])
            self.put(depth + 1, f"{t} *row = {pointer};")
            self.has_row = True
        for factor in range(pick.choice([0, 1, 1, 2])):
            self.put(depth + 1, f"{t} f{factor} = {self.row_of('k') if self.rows else self.value(False)};")
            self.names.append(f"f{factor}")
        if self.one_in(12 if self.usual else 5):
            self.put(depth + 1, f"{self.place(False)} = {pick.choice(['0', self.value(False)])};")
        found = [line for line in self.lines[-8:] if " s0 = " in line or " s1 = " in line]
        self.sums = [f"s{i}" for i in range(len(found))] + (["all"] if carried else [])
        inner_more, inner_close = self.loop(depth + 1, "j", pick.choice(["3", "17", "20"]) if fixed and self.one_in(2) else "m",
                                            pick.choice(["for"] * 6 + ["do"]))
        for _ in range(pick.choice([1, 1, 1, 1, 1, 2] if self.usual else [1, 1, 1, 2, 3])):
            self.inner(depth + 2)
        self.put(depth + 2, inner_more)
        self.put(depth + 1, inner_close)
        for name in self.sums:
            if name != "all" and not self.one_in(8):
                place = self.place(False)
                if self.columns:
                    place = f"{ARRAYS[t][1]}[{pick.randrange(3)}][{'i' if self.around else pick.choice('01p')}][k]"
                self.put(depth + 1, f"{place} {pick.choice(['=', '=', '+='])} {name};")
        if self.one_in(4):
            self.put(depth + 1, f"last = {self.value(False)};")
        self.put(depth + 1, more)
        self.put(depth, close)
        if self.rows and self.one_in(3):
            self.around_rows(depth)
        if self.around:
            self.put(1, "}")
        self.put(1, f"{ARRAYS[t][1]}[0][ROW][0] += last{' + all' if carried else ''};")
        self.put(0, "}")


def compare(compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(RandomNests(seed, functions).text)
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
            names = " ".join(sorted({pair[0].split()[0] for pair in pairs}))
            first = f", first {pairs[0][0]!r}, not {pairs[0][1]!r}" if pairs else ""
            wrong.append(f"seed {seed} {level}: status {got[0]}, {len(pairs)} other lines of {names or 'none'}{first}")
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
    parser.add_argument("--levels", default="-O0,-O2")
    parser.add_argument("--print", type=int, metavar="SEED", help="only print the program of this seed")
    options = parser.parse_args()
    if options.print is not None:
        print(RandomNests(options.print, options.functions).text, end="")
        return 0
    levels, compiler, wrong = options.levels.split(","), options.compiler.resolve(), 0
    with tempfile.TemporaryDirectory(prefix="ziran-nests-") as folder, ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.first, options.first + options.count)
        for lines in pool.map(lambda seed: compare(compiler, seed, options.functions, levels, Path(folder)), seeds):
            wrong += bool(lines)
            if lines:
                print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
