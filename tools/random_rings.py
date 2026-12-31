#!/usr/bin/env python3
"""Random C functions with loops that go around in small tables.

    python3 src/compiler/tools/random_rings.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_rings.py --first 500 --count 1000 --jobs 4

machine/rings.c writes out one round of such a loop and keeps the entries in registers. The tables
here are local, static or behind pointers, two of which often mean the same place, and have
entries of all types. Indexes are the turn and a number or something that is only known when the
program runs, and loops begin anywhere. Every function prints all tables and what it hands from
turn to turn. GCC -O0 is the reference.
"""

import random
import sys

from random_turns import main

TYPES = ["unsigned", "unsigned", "unsigned long", "unsigned char", "short", "int", "double", "double", "float"]
HEAD = """#include <stdint.h>
#include <stdio.h>
#include <string.h>
static unsigned long total;
static union { unsigned long bits[24]; unsigned char bytes[192]; } first, second;
static unsigned data[24];
static void *volatile hidden;
static void note(unsigned long bits) { total = (total ^ bits) * 0x100000001b3ul + (total >> 29); }
static void fill(void) {
  for (int i = 0; i < 24; i++) first.bits[i] = i * 0x0123456789abcdul + i, second.bits[i] = i * 0x1000003ul, data[i] = i * 2654435761u >> 7;
}
/* Tables of floats begin with small numbers. */
#define START(type, table) for (int i = 0; i < 16; i++) table[i] = (type)(((unsigned char *)table)[i * 3] % 29 + 1)
static void check(int number, double value) {
  total = number;
  if (value == value) { unsigned long bits; memcpy(&bits, &value, 8); note(bits); }
  for (int i = 0; i < 24; i++) note(first.bits[i]), note(second.bits[i]);
  printf("f%d %lx\\n", number, total);
}
"""
SIZES = (0, 1, 7, 8, 9, 16, 17, 24, 35, 64, 67)


class RandomRings:
    def __init__(self, seed, functions=24):
        self.random = random.Random(seed)
        lines = [HEAD]
        for number in range(functions):
            lines += self.function(number)
        lines.append("int main(void) {")
        for number in range(functions):
            for size in SIZES:
                other = self.random.choice(["second", "second", "first"])
                lines.append(f"  fill(); check({number}, f{number}((void *)first.bytes, (void *){other}.bytes, data, {size}, "
                             f"{self.random.choice([0, 0, 1, 5])}));")
        self.text = "\n".join([*lines, "  return 0;", "}", ""])

    def index(self):
        pick = self.random
        form = pick.randrange(12)
        mask = pick.choice([self.mask, self.mask, self.mask, self.mask, self.mask >> 1, 1])
        if form < 4:
            return f"i & {mask}"
        if form < 8:
            return f"(i + {pick.randrange(1, mask + 2)}) & {mask}"
        if form == 8:
            return pick.choice([f"(i - {pick.randrange(1, 4)}) & {mask}", f"({pick.randrange(9)} - i) & {mask}",
                                f"(i * {pick.choice([3, 5, 2])} + 1) & {mask}", f"(i << 1 | 1) & {mask}", f"(i ^ 3) & {mask}",
                                f"~i & {mask}"])
        if form == 9:
            return pick.choice(["2", "0", f"{mask}"])
        if form == 10:
            return pick.choice([f"((unsigned)i % {mask + 1}u)", f"((i & {mask}) + (i & 1)) % {mask + 1}"])
        return pick.choice([f"(i ^ start) & {mask}" if self.is_float else f"x & {mask}", f"z[i % 24] & {mask}", f"(i >> 1) & {mask}"])

    def table(self):
        return self.random.choice(self.tables)

    def value(self, depth=2):
        pick = self.random
        form = pick.randrange(9 if depth else 5)
        if form < 3:
            return f"{self.cast}{self.table()}[{self.index()}]"
        if form == 3:
            return pick.choice(["x", "y", "x", "y", f"{self.cast}i", "z[i % 24]", "3"])
        if form == 4:
            return pick.choice(["x", "7", f"{self.cast}i", "(i & 3)", "s" if self.is_float else "y"])
        sign = pick.choice(["+", "-", "*", "+", "^", "&", "|"])
        a, b = self.value(depth - 1), self.value(depth - 1)
        if self.is_float or sign in "+-*":
            return f"({a} {pick.choice('+-*') if self.is_float else sign} {b})"
        return f"({a} {sign} {b})"

    def rolled(self):
        """What a hash would do."""
        pick = self.random
        if self.is_float:
            return f"{self.value(1)} * 0.5 + {self.value(1)} * 0.25"
        name, count = pick.choice(["x", "y"]), pick.randrange(1, 31)
        return f"({name} << {count} | {name} >> {32 - count}) + {self.value(1)}"

    def statements(self):
        pick = self.random
        lines = []
        for _ in range(pick.randrange(1, 5)):
            form = pick.randrange(11)
            table = f"{self.table()}[{self.index()}]"
            if form < 4:
                lines.append(f"{table} = {self.rolled() if pick.randrange(2) else self.value()};")
            elif form < 6:
                lines.append(f"{table} {pick.choice(['+=', '-=', '+=', '*='])} {self.value(1)};".replace("*=", "*=" if self.type != "int" else "+="))
            elif form == 6:
                lines.append(f"x = {self.rolled()};")
            elif form == 7:
                lines.append(f"y = x; x = {self.value()};")
            elif form == 8:
                lines.append(f"{{ {self.type} old = {table}; {table} = {self.value(1)}; x += old; }}")
            elif form == 9:
                lines.append(pick.choice([f"s += {self.value(1)};", "last = i;", "x = y;", f"y = {table};"]))
            else:
                lines.append(f"z[i % 24] ^= {pick.choice(['i', '(unsigned)i * 7'])};")
        return lines

    def function(self, number):
        pick = self.random
        self.type = pick.choice(TYPES)
        self.is_float = self.type in ("double", "float")
        self.cast = "" if self.is_float or self.type == "unsigned long" else "(unsigned)"
        self.mask = pick.choice([3, 7, 7, 7, 15, 1])
        self.tables = pick.choice([["t"], ["t"], ["t"], ["t", "p"], ["t", "q"], ["t", "q"], ["p"], ["p", "q"]])
        scalar = self.type if self.is_float or self.type == "unsigned long" else "unsigned"
        lines = [f"__attribute__((noinline)) static double f{number}({self.type} *p, {self.type} *q, unsigned *z, int n, int start) {{",
                 f"  {scalar} x = 3, y = 5; double s = 0; long last = -1;"]
        if self.is_float:
            lines.append(f"  START({self.type}, p); if (q != p) START({self.type}, q);")
        kind = pick.randrange(4)
        lines.append(f"  static {self.type} t[16]; for (int i = 0; i < 16; i++) t[i] = p[i];" if kind == 0
                     else f"  {self.type} t[16]; for (int i = 0; i < 16; i++) t[i] = p[i];")
        if kind < 3:  # Another pointer leads to it.
            lines.append("  hidden = t; if (n & 1) q = hidden;")
        counter = pick.choice(["int", "unsigned", "unsigned", "long"])
        first = pick.choice(["0", "0", "0", "16", "3", "start", "n / 2"])
        last = pick.choice(["n", "n", "n + 5", "64", "48", "n * 2"])
        body = " ".join(self.statements())
        head, tail = f"for ({counter} i = {first}; i < ({counter})({last}); i++) {{", "}"
        if pick.randrange(6) == 0:
            head, tail = f"{{ {counter} i = {first}; do {{", f"}} while (++i < ({counter})({last})); last += i; }}"
        lines += [f"  {head}", f"    {body}", f"  {tail}",
                  "  if (p != q) for (int i = 0; i < 16; i++) p[i] = t[i];"]
        if self.is_float:
            lines.append("  for (int i = 0; i < 16; i++) { if (p[i] != p[i]) p[i] = 1; if (q[i] != q[i]) q[i] = 1; }")
        return [*lines, "  return s + x * 3 + (double)y + last;", "}"]


if __name__ == "__main__":
    sys.exit(main(RandomRings, __doc__))
