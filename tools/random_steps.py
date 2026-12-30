#!/usr/bin/env python3
"""Random short C functions that set, copy and overwrite a few variables.

    python3 src/compiler/tools/random_steps.py                      # 100 programs through ziran cc and GCC
    python3 src/compiler/tools/random_steps.py --first 500 --count 1000 --jobs 8
    python3 src/compiler/tools/random_steps.py --shrink 11 32       # seed 11, function f32, as short as possible

A compiler that takes the present value of a variable for an earlier one, or keeps one in
a register that something else needs, shows it here. Every function prints its own line,
so a difference names a few lines of C. The programs have no undefined behaviour, apart
from overflow, which -fwrapv defines. GCC -O0 is the reference; --shrink also asks GCC -O2
and Clang -O2, and gives up if these three do not agree. --compiler names the compiler.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OPTIONS = ["-std=gnu11", "-w", "-fwrapv", "-fno-strict-aliasing"]

TYPES = ["signed char", "unsigned char", "short", "unsigned short", "int", "int", "unsigned",
         "unsigned", "long", "long", "long", "unsigned long", "unsigned long", "_Bool"]
NUMBERS = [0, 1, 2, 3, 4, 5, 7, 8, 10, 12, 15, 16, 31, 63, 64, 100, 127, 128, 255, 256, 1000, 4095, 32767,
           65535, 65536, 0x7fffffff]
WIDE = ["0x80000000l", "0xffffffffl", "0x7fffffffffffffffl", "(-0x7fffffffffffffffl - 1)",
        "0x123456789abcdefl", "0x8000000000000000ul"]


class RandomSteps:
    def __init__(self, seed, functions=60):
        self.random = random.Random(seed)
        self.functions = functions

    def constant(self):
        r = self.random.randrange(12)
        if r == 0:
            return self.random.choice(WIDE)
        number = self.random.choice(NUMBERS)
        return f"(-{number})" if r < 4 else f"{number}{self.random.choice(['', '', '', 'u', 'l'])}"

    def real(self):
        """A variable or a number with a fraction."""
        r = self.random.randrange(12)
        if r < 8 and self.reals:
            return self.random.choice(self.reals)
        if r < 10:
            return f"({self.random.choice(['double', 'float'])}){self.random.choice(self.names)}"
        return self.random.choice(["0.5", "-2.25", "1e9", "3.0f", "-0.0", "real", "0.1", "1e-3f"])

    def real_step(self):
        r = self.random.randrange(8)
        if r == 0:
            return f"-{self.random.choice(self.reals)}"
        if r == 1:
            return f"{self.condition()} ? {self.real()} : {self.real()}"
        if r == 2:
            return f"half({self.real()}, {self.value()})"
        if r == 3:
            return f"(float){self.real()}"
        operation = ["+", "-", "*"]
        if r == 4:
            return (f"({self.real()} {self.random.choice(operation)} {self.real()}) {self.random.choice(operation)} "
                    f"{self.real()}")
        return f"{self.real()} {self.random.choice(operation)} {self.real()}"

    def value(self):
        """A variable, a number or a place in memory."""
        r = self.random.randrange(20)
        if r == 19 and self.reals:
            return f"whole({self.real()})"
        if r < 12:
            return self.random.choice(self.names)
        if r < 16:
            return self.constant()
        return self.memory()

    def memory(self):
        name = self.random.choice(self.names)
        return self.random.choice([f"m[{name} & 7]", f"m[{self.random.randrange(8)}]", "*p", "shared", "small.b",
                                   f"small.a[{name} & 3]", f"((unsigned char *)m)[{name} & 31]", "at->c", "at->d"])

    def condition(self):
        r = self.random.randrange(5)
        if self.reals and self.random.randrange(4) == 0:
            return f"{self.real()} {self.random.choice(['<', '>', '<=', '>=', '==', '!='])} {self.real()}"
        a = self.value()
        if r == 0:
            return a
        if r == 1:
            return f"{a} & {self.constant()}"
        if r == 2:
            return (f"{a} {self.random.choice(['<', '>', '=='])} {self.value()} {self.random.choice(['&&', '||'])} "
                    f"{self.value()} {self.random.choice(['!=', '<='])} {self.value()}")
        return f"{a} {self.random.choice(['<', '>', '<=', '>=', '==', '!='])} {self.value()}"

    def step(self):
        """One calculation, or two in one another."""
        r = self.random.randrange(17)
        a = self.value()
        if r < 2:
            return a
        if r == 2:
            return f"{self.random.choice(['-', '~', '!'])}{self.random.choice(self.names)}"
        if r == 3:
            return f"({self.random.choice(TYPES)}){a}"
        if r == 4:
            return f"{a} {self.random.choice(['<<', '>>'])} ({self.value()} & 31)"
        if r == 5:
            return f"{a} {self.random.choice(['<<', '>>'])} {self.random.randrange(32)}"
        if r == 6:
            return f"{a} {self.random.choice(['/', '%'])} {self.random.choice([2, 3, 4, 7, 8, 10, 16, 100, 255])}"
        if r == 7:
            return f"{a} {self.random.choice(['/', '%'])} (({self.value()} & 15) + 1)"
        if r == 8:
            return f"{self.condition()} ? {a} : {self.value()}"
        if r == 9:
            return f"{self.random.choice(['twice', 'added', 'low'])}({a}, {self.value()})"
        if r == 10:
            return self.condition()
        operation = ["+", "-", "*", "&", "|", "^"]
        if r < 14:
            return f"{a} {self.random.choice(operation)} {self.value()}"
        return (f"({a} {self.random.choice(operation)} {self.value()}) {self.random.choice(operation)} "
                f"{self.value()}")

    def target(self):
        return self.memory() if self.random.randrange(6) == 0 else self.random.choice(self.names)

    def statements(self, count, depth, loop, by):
        return [by + line for _ in range(count) for line in self.statement(depth, loop)]

    def statement(self, depth, loop):
        r = self.random.randrange(21 if depth else 12)
        if self.reals and r < 4:
            target = "real" if self.random.randrange(6) == 0 else self.random.choice(self.reals)
            return [f"{target} {self.random.choice(['=', '=', '=', '+=', '*='])} {self.real_step()};"]
        if r < 8:
            return [f"{self.target()} = {self.step()};"]
        if r < 10:
            return [f"{self.target()} {self.random.choice(['+=', '-=', '^=', '|=', '&=', '*='])} {self.value()};"]
        if r == 10:
            return [f"{self.random.choice(self.names)}{self.random.choice(['++', '--'])};"]
        if r == 11:
            if loop and self.random.randrange(2):
                return [f"if ({self.condition()}) {self.random.choice(['break', 'continue'])};"]
            return [f"if ({self.condition()}) return {self.step()};"]
        inner = self.statements(self.random.randrange(1, 4), depth - 1, loop or r > 16, "  ")
        if r < 16:
            other = ["} else {", *self.statements(self.random.randrange(1, 3), depth - 1, loop, "  ")]
            return [f"if ({self.condition()}) {{", *inner, *(other if r > 13 else []), "}"]
        self.loops += 1
        i, turns = f"i{self.loops}", self.random.randrange(1, 9)
        if r == 16:
            cases = [line for number in self.random.sample(range(4), 3)
                     for line in [f"case {number}:", *self.statements(1, 0, False, "  "),
                                  *(["  break;"] if self.random.randrange(3) else [])]]
            return [f"switch ({self.random.choice(self.names)} & 3) {{", *cases, "}"]
        if r == 20:
            # Enough cases for a table, in a loop like that of an interpreter.
            by, first = self.random.choice([(7, 0), (7, 3), (15, 0), (15, -2)]), self.random.choice(self.names)
            cases = [line for number in self.random.sample(range(by[0] + 1), self.random.randrange(5, by[0] + 1))
                     for line in [f"case {number + by[1]}:",
                                  *self.statements(self.random.randrange(1, 3), 0, True, "  "),
                                  *([f"  {self.random.choice(['break', 'break', 'continue'])};"]
                                    if self.random.randrange(5) else [])]]
            other = ["default:", *self.statements(1, 0, True, "  ")] if self.random.randrange(2) else []
            value = self.random.choice([f"((unsigned char *)m)[({i} + {first}) & 63]", f"codes[{i} & 15]",
                                        f"m[{i} & 7]", first])
            return [f"for (int {i} = 0; {i} < {3 * turns}; {i}++) {{", *(inner if self.random.randrange(2) else []),
                    f"switch (({value} & {by[0]}) + {by[1]}) {{", *cases, *other, "}", "}"]
        if r == 17:
            return [f"for (int {i} = {turns}; {i}-- > 0;) {{", *inner, f"  {self.random.choice(self.names)} += {i};", "}"]
        if r == 18:
            return [f"int {i} = {turns};", "do {", *inner, f"}} while (--{i} > 0 && ({self.condition()}));"]
        return [f"for (long {i} = 0; {i} < {turns}; {i}++) {{", *inner,
                f"  {self.random.choice(self.names)} ^= m[{i} & 7];", "}"]

    def function(self, number):
        self.loops = 0
        # A few functions have more variables than the processor has registers.
        many = self.random.randrange(6) == 0
        count = self.random.randrange(1, 11 if many else 5)
        self.names = [f"v{i}" for i in range(count)]
        self.reals = []
        reals = 0 if self.random.randrange(3) else self.random.randrange(1, 18 if many else 5)
        given = self.random.randrange(reals + 1) if reals else 0
        parameters = [f"{self.random.choice(TYPES)} {name}" for name in self.names]
        parameters += [f"{self.random.choice(['double', 'double', 'float'])} r{i}" for i in range(given)]
        order = list(range(len(parameters)))
        self.random.shuffle(order)
        lines = []
        self.reals = [f"r{i}" for i in range(given)]
        for i in range(given, reals):
            lines.append(f"  {self.random.choice(['double', 'double', 'float'])} r{i} = {self.real()};")
            self.reals.append(f"r{i}")
        for i in range(count, count + (self.random.randrange(6, 20) if many else self.random.randrange(1, 5))):
            lines.append(f"  {self.random.choice(TYPES)} v{i} = {self.step()};")
            self.names.append(f"v{i}")
        lines += self.statements(self.random.randrange(20, 50) if many else self.random.randrange(2, 14), 2,
                                 False, "  ")
        if many:  # They are all still needed at the end.
            lines += [f"  {self.names[0]} ^= {name};" for name in self.names[1:]]
        lines += [f"  {self.names[0]} += whole({name});" for name in self.reals]
        lines.append(f"  return {self.step()};")
        kind = self.random.choice(["static ", "static ", "", "__attribute__((noinline)) static "])
        arguments = [f"in[({(k * 7 + 3)} * k + {k}) % INPUTS]" for k in range(count)]
        arguments += [f"in[({k + 2} * k + {k}) % INPUTS] / 8.0" for k in range(given)]
        parameters, arguments = (", ".join(items[k] for k in order) for items in (parameters, arguments))
        return (f"{kind}{self.random.choice(TYPES)} f{number}({parameters}) {{\n" + "\n".join(lines) + "\n}\n",
                f"  reset();\n  for (unsigned long k = 0; k < 2 * INPUTS; k++) note(f{number}({arguments}));\n"
                f"  show({number});\n")

    def text(self):
        made = [self.function(number) for number in range(self.functions)]
        return """#include <stdio.h>
#include <string.h>
static const long in[] = {0, 1, -1, 2, 5, 7, 10, 100, -7, 127, 128, 255, 256, -129, 32768, 65535, 0x7fffffff,
  -0x7fffffffl - 1, 0xffffffffl, 0x100000000l, 0x123456789abcdefl, 0x7fffffffffffffffl, -0x7fffffffffffffffl - 1};
#define INPUTS (sizeof in / sizeof *in)
struct place { int a[4]; unsigned char b; short c; long d; };
static long m[8];
static const unsigned char codes[16] = {3, 0, 7, 2, 2, 5, 1, 9, 4, 15, 6, 0, 11, 8, 3, 12};
long shared, *p = m + 2;
static double real, halves;
static struct place small;
struct place *at = &small;
static unsigned long total;
static long whole(double d) { return d > -1e18 && d < 1e18 ? (long)d : 3; }
static void note(long n) { total = (total ^ (unsigned long)n) * 0x100000001b3ul + (total >> 29); }
static void reset(void) {
  total = 0;
  for (int i = 0; i < 8; i++) m[i] = in[3 * i % INPUTS];
  shared = 3;
  real = halves = -1.5;
  small = (struct place){{1, -2, 300, 40000}, 5, -6, 7};
}
static void show(int number) {
  for (int i = 0; i < 8; i++) note(m[i]);
  note(shared); note(small.a[0]); note(small.a[1]); note(small.a[2]); note(small.a[3]); note(small.b);
  note(small.c); note(small.d); note(whole(real * 64)); note(whole(halves));
  printf("f%d %lx\\n", number, total);
}
static long twice(long a, long b) { a += b; b = a; return a + b; }
__attribute__((noinline)) static int added(int a, long b) { shared += b; return a + (int)shared; }
__attribute__((noinline)) static double half(double a, int b) { halves += b; return a / 2 + b; }
static inline unsigned low(unsigned a, unsigned char b) { return a > b ? b : a; }
""" + "\n".join(text for text, _ in made) + "\nint main(void) {\n" + "".join(call for _, call in made) + \
            "  return 0;\n}\n"


def run(*command, limit=60):
    try:
        done = subprocess.run([str(part) for part in command], capture_output=True, text=True, timeout=limit,
                              env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
        return done.returncode, done.stdout, done.stderr
    except subprocess.TimeoutExpired:
        return "timeout", "", ""


def result(compiler, source, output):
    """What the program prints, or None if COMPILER does not take it."""
    return run(output)[:2] if run(*compiler, *OPTIONS, source, "-o", output)[0] == 0 else None


def compare(compiler, seed, functions, levels, folder):
    """The differences of one program from GCC's."""
    source = folder / f"{seed}.c"
    source.write_text(RandomSteps(seed, functions).text())
    wanted = result(["gcc", "-O0"], source, folder / f"{seed}.gcc")
    if not wanted or wanted[0] != 0:
        return [f"seed {seed}: GCC's program gives {wanted}"]
    wrong = []
    for level in levels:
        got = result([compiler, "cc", level], source, folder / f"{seed}{level}")
        if not got:
            wrong.append(f"seed {seed} {level}: not compiled")
        elif got != wanted:
            names = [a.split()[0] for a, b in zip(wanted[1].splitlines(), got[1].splitlines()) if a != b]
            wrong.append(f"seed {seed} {level}: status {got[0]}, other results of {' '.join(names) or 'none'}")
    for made in folder.glob(f"{seed}[.-]*"):
        made.unlink()
    return wrong


def shrink(compiler, seed, functions, number, level, folder):
    """The function as short as it still differs, or None if it does not differ alone."""
    text = RandomSteps(seed, functions).text()
    head = text[:text.index("}\n", text.index("static inline unsigned low")) + 2]
    lines = re.search(rf"^[^\n]*\bf{number}\([^\n]*{{\n.*?^}}$", text, re.M | re.S)[0].split("\n")
    call = re.search(rf"^  reset\(\);\n[^\n]*note\(f{number}\(.*\n  show\({number}\);\n", text, re.M)[0]
    source = folder / "short.c"

    def differs(body):
        source.write_text(head + "\n".join(body) + "\nint main(void) {\n" + call + "  return 0;\n}\n")
        ours = result([compiler, "cc", level], source, folder / "ours")
        return ours and all(
            answer and answer[0] == 0 and answer != ours and answer == first
            for first in [result(["gcc", "-O0"], source, folder / "first")]
            for answer in [first, result(["gcc", "-O2"], source, folder / "second"),
                           result(["clang", "-O2"], source, folder / "third")])

    def shorter(body):
        for size in (8, 4, 2, 1):
            yield from (body[:i] + body[i + size:] for i in range(1, len(body) - size))
        for i, line in enumerate(body[1:-1], 1):
            if line.endswith("{"):  # A block without its first and last line.
                space = line[:len(line) - len(line.lstrip())]
                end = next((k for k in range(i + 1, len(body)) if body[k] == space + "}"), None)
                if end:
                    yield body[:i] + body[i + 1:end] + body[end + 1:]
            simple = re.match(r"(\s*(?:[\w ]+ )?v\d+ )[-+^|&*]?= .{3,};$", line)
            if simple:
                yield from (body[:i] + [f"{simple[1]}= {value};"] + body[i + 1:] for value in ("1", "v0"))

    if not differs(lines):
        return None
    while True:
        found = next((body for body in shorter(lines) if differs(body)), None)
        if not found:
            return "\n".join(lines)
        lines = found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--first", type=int, default=1)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--functions", type=int, default=60, help="in each program")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--levels", default="-O0,-O1,-O2")
    parser.add_argument("--shrink", type=int, nargs=2, metavar=("SEED", "FUNCTION"))
    options = parser.parse_args()
    levels, compiler = options.levels.split(","), options.compiler.resolve()
    with tempfile.TemporaryDirectory(prefix="ziran-steps-") as folder:
        if options.shrink:
            text = shrink(compiler, options.shrink[0], options.functions, options.shrink[1], levels[-1], Path(folder))
            print(text or "GCC and Clang do not agree here, or the function is right alone")
            return 0
        with ThreadPoolExecutor(options.jobs) as pool:
            seeds = range(options.first, options.first + options.count)
            wrong = 0
            for lines in pool.map(lambda seed: compare(compiler, seed, options.functions, levels, Path(folder)), seeds):
                wrong += bool(lines)
                if lines:
                    print("\n".join(lines), flush=True)
    print(f"{options.count} programs of {options.functions} functions, {wrong} wrong")
    return wrong != 0


if __name__ == "__main__":
    sys.exit(main())
