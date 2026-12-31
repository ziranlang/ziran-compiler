#!/usr/bin/env python3
"""Random C functions with loops around one that runs until its floats say so.

    python3 src/compiler/tools/random_lanes.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_lanes.py --first 500 --count 1000 --jobs 4

machine/lanes.c does several turns of such a loop at once. The inner loops here end after any
number of turns or at once, with comparisons of all kinds, also of a NaN, before, between and
behind the calculations. What is behind them reads any of their floats and counters. Some have a
test in front of them. Every function prints what it leaves in memory and in its variables. GCC
-O0 is the reference.
"""

import random
import sys

from random_turns import main

HEAD = """#include <math.h>
#include <stdio.h>
#include <string.h>
static double in[24], out[24];
static unsigned long total;
static void note(double value) {
  unsigned long bits = 0;
  if (value == value) memcpy(&bits, &value, 8);
  total = (total ^ bits) * 0x100000001b3ul + (total >> 29);
}
static void fill(void) {
  for (int i = 0; i < 24; i++) in[i] = (i * 7 % 11) * 0.37 - 1, out[i] = i;
  in[5] = NAN; in[14] = INFINITY; in[19] = 0;
}
static void check(int number, double value) {
  total = number;
  note(value);
  for (int i = 0; i < 24; i++) note(out[i]);
  printf("f%d %lx\\n", number, total);
}
"""
SIZES = (0, 1, 3, 4, 5, 6, 9, 17, 24)


class RandomLanes:
    def __init__(self, seed, functions=24):
        self.random = random.Random(seed)
        lines = [HEAD]
        for number in range(functions):
            lines += self.function(number)
        lines.append("int main(void) {")
        for number in range(functions):
            for size in SIZES:
                values = [self.random.choice(["0.3", "-1.25", "0.0", "2.5", "-0.7"]) for _ in range(2)]
                lines.append(f"  fill(); check({number}, f{number}(in, out, {size}, {', '.join(values)}, "
                             f"{self.random.choice([0, 1, 7, 40])}));")
        self.text = "\n".join([*lines, "  return 0;", "}", ""])

    def value(self, depth=2):
        pick = self.random
        form = pick.randrange(11 if depth else 5)
        if form < 3:
            return pick.choice(self.names)
        if form == 3:
            return pick.choice(["c", "d", "u"])
        if form == 4:
            return pick.choice(["0.5", "2", "1.0", "-0.25", "1e-3", "3.0", "(double)m"])
        if form == 5:
            return f"fabs({self.value(depth - 1)})"
        if form == 6:
            return f"-({self.value(depth - 1)})"
        if form == 7:
            name = pick.choice(self.names)
            return f"sqrt({name} * {name} + 1.0)"
        return f"({self.value(depth - 1)} {pick.choice('+-**/')} {self.value(depth - 1)})"

    def test(self):
        """True for the numbers that let the loop go on, most of the time."""
        pick = self.random
        x, y = pick.choice(self.names), pick.choice(self.names)
        return pick.choice([
            f"{x} * {x} + {y} * {y} < 4", f"{x} * {x} + {y} * {y} < 4", f"fabs({x} - {self.value(1)}) > 1e-3",
            f"{x} < 9.5", f"{x} <= {self.value(1)} + 3", f"{x} != {self.value(0)}", f"!({x} >= 3 + {self.value(0)})",
            f"!({x} > 5)", f"-{x} <= 8", f"{x} >= {self.value(1)} - 6", f"!({x} == {self.value(1)})", f"{x} == {x}", f"{x} <= 3", f"{x} < 3", f"{x} >= -2", f"!({x} > 3)"])

    def updates(self, count):
        pick = self.random
        lines = []
        for _ in range(count):
            name = pick.choice(self.names)
            form = pick.randrange(9)
            if form == 8:
                lines.append(f"{name} {pick.choice('+-')}= {pick.choice(['1', '0.5'])};")
            elif form == 0:
                lines.append(f"{{ double old = {name}; {name} = {self.value()}; {pick.choice(self.names)} = old * {self.value(1)}; }}")
            elif form == 1:
                lines.append(f"{name} = 0.5 * ({name} + u / {name});")
            elif form == 2:
                lines.append(f"{pick.choice(['e', 'g'])} = {self.value(1)};")
            elif form == 3:
                lines.append(pick.choice(["w += 3;", "w = m * 5;", "w ^= m;", f"{name} += w;"]))
            else:
                lines.append(f"{name} = {self.value()};")
        return " ".join(lines)

    def inner(self):
        pick = self.random
        most = pick.choice(["40", "13", "limit", "limit", "2"])
        one, two = self.updates(pick.randrange(2, 5)), self.updates(pick.randrange(0, 3))
        form = pick.randrange(7)
        if form < 2:
            return f"while (m < {most} && {self.test()}) {{ {one} {two} m++; }}"
        if form == 2:
            return f"for (; m < {most}; m++) {{ {one} if (!({self.test()})) break; {two} }}"
        if form == 3:
            return f"do {{ {one} {two} }} while (++m < {most} && {self.test()});"
        if form == 4:
            return f"for (;;) {{ if (m >= {most}) break; {one} m++; if ({self.test()}) {{ {two} }} else break; }}"
        if form == 5:
            return f"while ({self.test()}) {{ {one} if (++m > {most}) break; {two} }}"
        return f"while ({self.test()} && m++ < {most}) {{ {one} {two} }}"

    def behind(self):
        pick = self.random
        lines = []
        for _ in range(pick.randrange(1, 4)):
            name = pick.choice(self.names)
            lines.append(pick.choice([
                "count += m;", f"sum += {name};", f"sum = sum * 0.5 + {name};", f"last = {name};", "count ^= w + m;",
                f"y[k] = {name};", f"count += {name} > 1;", "count = count * 3 + m;", f"if (m > 3) sum -= {name};",
                "sum += e;", "last = g;", "k += m == 1;", f"y[k] += {name} * m;"]
                [:pick.choice([5, 5, 7, 9, 13])]))
        return " ".join(lines)

    def function(self, number):
        pick = self.random
        self.names = ["x", "z", "r", "s"][:pick.choice([1, 2, 2, 3, 4])]
        starts = ["0", "k * 0.21 - 1", "c", "a[k]", "1.0", "u", "k / 7.0", "d * k"]
        if pick.randrange(4):
            starts.remove("a[k]")
        kind = pick.choice(["int", "int", "long", "unsigned"])
        first, size = pick.choice(["0", "0", "2"]), pick.choice(["n", "n", "n", "21"])
        size = "(unsigned)n" if kind == "unsigned" and size == "n" else size
        front = [f"double u = {pick.choice(starts[:-3] if pick.randrange(2) else ['k + 0.5'])};".replace("= u;", "= d;")]
        front += [f"double {name} = {pick.choice(starts)};" for name in self.names]
        front.append(f"int m = {pick.choice(['0', '0', '0', '0', '1', 'limit / 9', 'limit / 9', 'k % 3'])}, w = {pick.choice(['1', '1', 'limit', 'limit', 'k'])};")
        outside = "double e = 1, g = 2;"
        if pick.randrange(2):
            front.append(outside)
            outside = ""
        inner = self.inner()
        if pick.randrange(5) == 0:
            extra = pick.choice(["", f"{pick.choice(self.names)} = {self.value(1)}; ", "w = 100 / (m + 1); ", "u = a[k]; "])
            inner = f"if ({pick.choice([self.test(), 'limit > 1', 'u > 0.4', 'k != 6'])}) {{ {extra}{inner} }}"
        body = f"{' '.join(front)}\n    {inner}\n    {self.behind()}"
        head = f"for ({kind} k = {first}; k < {size}; k++) {{"
        tail = "}"
        if pick.randrange(6) == 0:
            head, tail = f"{kind} k = {first}; if (k < {size}) do {{", f"}} while (++k < {size});"
        lines = [f"__attribute__((noinline)) static double f{number}(const double *a, double *{'restrict ' if pick.randrange(2) else ''}y, "
                 "int n, double c, double d, int limit) {",
                 f"  double sum = 0.25, last = 0; long count = 1; {outside}", f"  {head}", f"    {body}", f"  {tail}"]
        return [*lines, f"  return sum + last * 3 + count{' + e * g' if outside else ''};", "}"]


if __name__ == "__main__":
    sys.exit(main(RandomLanes, __doc__))
