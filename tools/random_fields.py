#!/usr/bin/env python3
"""Random C functions that calculate with the fields of structs in arrays.

    python3 src/compiler/tools/random_fields.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_fields.py --first 500 --count 1000 --jobs 4

machine/memory.c says that a[i].x and a[j].y never overlap, and machine/pairs.c calculates two
floats at once that go to neighbouring fields. Here two pointers often mean the same struct,
fields are read again after another one was written, and a pointer to a single field crosses
them. Every function prints what it leaves in memory. GCC -O0 is the reference.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import random
import sys
import tempfile

from random_steps import ROOT, result

ELEMENTS = 6
NUMBERS = ["0.5", "2.0", "0.25", "-1.5", "3.0", "0.001", "1.0", "-0.125"]


class RandomFields:
    def __init__(self, seed, functions=30):
        self.random = random.Random(seed)
        self.structs = [self.struct(number) for number in range(4)]
        lines = ["#include <stdio.h>", "#include <string.h>"]
        for number, fields in enumerate(self.structs):
            lines.append(f"typedef struct {{ {' '.join(f'{kind} {name};' for kind, name in fields)} }} S{number};")
            lines.append(f"static S{number} a{number}[{ELEMENTS}], b{number}[{ELEMENTS}];")
        lines += self.checks()
        for number in range(functions):
            lines += self.function(number)
        lines += ["int main(void) {", "  for (int i = 0; i < 6; i++) for (int j = 0; j < 6; j++) {"]
        for number in range(functions):
            struct = self.used[number]
            lines.append(f"    fill(); f{number}(a{struct}, i % 3 ? b{struct} : a{struct}, i, j); check({number});")
        self.text = "\n".join([*lines, "  }", "  return 0;", "}", ""])

    def struct(self, number):
        pick = self.random
        count = pick.choice([2, 3, 4, 7, 8])
        kinds = pick.choice([["double"], ["double"], ["double", "double", "double", "float", "long", "int"],
                             ["double", "double", "int"]])
        fields = [(pick.choice(kinds), f"m{k}") for k in range(count)]
        at = pick.randrange(count - 1)
        fields[at:at + 2] = [("double", "x"), ("double", "y")]
        if pick.randrange(2):
            fields.append(("double", "v[4]"))
        return fields

    def checks(self):
        """Functions that fill the arrays and print a sum of all their fields."""
        fill = ["static void fill(void) {", "  int n = 1;"]
        check = ["static void check(int number) {", "  unsigned long s = number, w;"]
        for number, fields in enumerate(self.structs):
            for array in (f"a{number}", f"b{number}"):
                for lines in (fill, check):
                    lines.append(f"  for (int i = 0; i < {ELEMENTS}; i++) {{")
                for kind, name in [(kind, part) for kind, name in fields for part in self.parts(name)]:
                    of, by = f"{array}[i].{name}", "* 0.75" if kind == "double" else ""
                    fill.append(f"    {of} = ({kind})(n++ % 37 - 9){by};")
                    if kind in ("double", "float"):
                        check.append(f"    {{ double d = {of}; d = d != d ? 7 : d + 0.0; memcpy(&w, &d, 8); }}")
                    else:
                        check.append(f"    w = (unsigned long){of};")
                    check.append("    s = (s ^ w) * 0x100000001b3ul + (s >> 31);")
                for lines in (fill, check):
                    lines.append("  }")
        return [*fill, "}", *check, '  printf("f%d %lx\\n", number, s);', "}"]

    def parts(self, name):
        return [f"v[{n}]" for n in range(4)] if name == "v[4]" else [name]

    def field(self, fields, kind="double"):
        """A field of this kind of one of the structs that a function knows."""
        name = self.random.choice([name for its, name in fields if its == kind])
        name = name.replace("v[4]", self.random.choice(["v[1]", "v[j & 3]", "v[i & 3]", "v[k & 3]", "v[(k & 1) + 2]"]))
        return self.random.choice(["p->", "q->", "r->", "u[i].", "v[j].", "u[k].", "v[k].", "u[(i + 1) % 6]."]) + name

    def value(self, fields, deep=2):
        pick = self.random
        if not deep or pick.randrange(4) == 0:
            return pick.choice([self.field(fields), self.field(fields), pick.choice(NUMBERS), "t0", "t1", "*w"])
        return f"({self.value(fields, deep - 1)} {pick.choice('+-*+-*/')} {self.value(fields, deep - 1)})"

    def sources(self, near):
        """Two pairs of neighbours and whose they are."""
        pick = self.random
        return [pick.choice(near) for _ in range(2)], [pick.choice(["p->", "q->", "r->", "u[k].", "v[i]."])
                                                       for _ in range(2)]

    def again(self, fields):
        """Two calculations with the same pairs, and one of their fields changes in between."""
        near = [("x", "y")]
        sources = self.sources(near)
        return [*self.both(fields, sources), f"{self.field(fields[:-1])} = {self.value(fields, 1)};",
                *self.both(fields, sources)]

    def both(self, fields, sources=None):
        """The same calculation for two neighbouring fields, or almost the same."""
        pick = self.random
        near = [(x[1], y[1]) for x, y in zip(fields, fields[1:]) if x[0] == y[0] == "double" and y[1] != "v[4]"]
        if fields[-1][1] == "v[4]":
            near += [("v[0]", "v[1]"), ("v[1]", "v[2]"), ("v[2]", "v[3]")]
        first, second = pick.choice(near)
        base = pick.choice(["p->", "q->", "u[k].", "v[j]."])
        others, bases = sources or self.sources(near)
        by = pick.choice([self.field(fields), "t0", "t1", pick.choice(NUMBERS), "*w"])
        signs = [pick.choice("+-*/"), pick.choice("+-*")]
        form = pick.randrange(4)
        lines = []
        for k, name in enumerate((first, second)):
            x, y = (f"{bases[n]}{others[n][k]}" for n in (0, 1))
            if pick.randrange(8) == 0:
                x = self.field(fields)
            own = f"{base}{name}"
            lines.append([f"{own} = {x} {signs[0]} {y};", f"{own} {signs[1]}= {x} * {by};",
                          f"{own} = ({x} {signs[0]} {by}) {signs[1]} {y};",
                          f"{own} {signs[1]}= t{k} * {by} {signs[1]} {x};"][form])
        if pick.randrange(3) == 0:
            lines.insert(1, pick.choice([f"{self.field(fields)} = {self.value(fields, 1)};",
                                         f"t0 = {self.field(fields)};",
                                         "*w += 1.0;"]))
        if pick.randrange(4) == 0:
            lines.reverse()
        return lines

    def function(self, number):
        pick = self.random
        if not number:
            self.used = []
        struct = pick.randrange(len(self.structs))
        self.used.append(struct)
        fields = self.structs[struct]
        one = pick.choice([name for kind, name in fields[:-1] if kind == "double"])
        lines = [f"__attribute__((noinline)) void f{number}(S{struct} *u, S{struct} *v, int i, int j) {{",
                 f"  S{struct} *p = &u[i], *q = &v[j], *r = &u[j];",
                 f"  double *w = &{pick.choice(['u[j]', 'v[i]', 'u[2]'])}.{one};",
                 "  double t0 = p->x, t1 = q->x;",
                 f"  for (int k = {pick.choice('0ij')}; k < {ELEMENTS}; k++) {{"]
        whole = [(kind, name) for kind, name in fields if kind in ("int", "long")]
        for _ in range(pick.randrange(1, 6)):
            form = pick.randrange(10)
            if form < 4:
                lines += [f"    {line}" for line in self.both(fields)]
            elif form < 6:
                lines += [f"    {line}" for line in self.again(fields)]
            elif form == 6 and whole:
                kind, name = pick.choice(whole)
                lines.append(f"    {self.field(fields, kind)} += ({kind}){self.field(fields, kind)} * 3 + k;")
            elif form == 7:
                lines.append(f"    t{pick.randrange(2)} = {self.value(fields)};")
            elif form == 8:
                lines.append(f"    if ({self.field(fields)} > {self.value(fields, 1)}) *w = {self.value(fields)};")
            else:
                lines.append(f"    {self.field(fields)} = {self.value(fields)};")
        return [*lines, "  }", "  *w += t0 - t1;", "}"]


def compare(compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(RandomFields(seed, functions).text)
    wanted = result(["gcc", "-O0", "-ffp-contract=off"], source, folder / f"{seed}.gcc")
    if not wanted or wanted[0] != 0:
        return [f"seed {seed}: GCC's program gives {wanted}"]
    wrong = []
    for level in levels:
        got = result([compiler, "cc", level], source, folder / f"{seed}{level}")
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
        print(RandomFields(options.print, options.functions).text, end="")
        return 0
    levels, compiler, wrong = options.levels.split(","), options.compiler.resolve(), 0
    with tempfile.TemporaryDirectory(prefix="ziran-fields-") as folder, ThreadPoolExecutor(options.jobs) as pool:
        seeds = range(options.first, options.first + options.count)
        for lines in pool.map(lambda seed: compare(compiler, seed, options.functions, levels, Path(folder)), seeds):
            wrong += bool(lines)
            if lines:
                print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
