#!/usr/bin/env python3
"""Check the machine code that `ziran build --target native --gpu` writes.

    python3 src/compiler/tools/test_gpu_x86.py --compiler PATH/ziran-compile
    python3 src/compiler/tools/test_gpu_x86.py --compiler PATH/ziran-compile --random 200

Every program runs interpreted, built with Clang and built on the GPU. Output, errors and
exit status must be the same. The GPU must also write the same bytes as its rules do when
they run on the processor. The compiler must be one that can load libraries, so not one
that FTLC built. ZIRAN_GPU names the device. The fixed programs cover each operation, trap
and call. The random ones are C with loops, memory and calls for an even seed, and
JavaScript with values of any type for an odd one. The file's name has the seed.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / "src/compiler/gpu/tests/x86"
RUNNER = str(ROOT / "ziran")

INTEGERS = {"int": ("i", 32), "unsigned": ("u", 32), "long long": ("l", 64),
            "unsigned long long": ("m", 64)}
FLOATS = {"float": "f", "double": "d"}
CONSTANTS = [0, 1, 2, 3, 7, 8, 31, 100, 127, 128, 255, 256, 4095, 65535, 65536, 0x7fffffff]


class Random:
    """One random C program. Division and conversion stay in range, so nothing traps."""

    def __init__(self, seed):
        self.r = random.Random(seed)
        self.functions = []

    def constant(self, kind):
        if kind in FLOATS:
            value = self.r.choice([0.0, 1.0, -1.0, 0.5, 3.25, -100.75, 1e10, 1e-3, 16777217.0])
            return f"(({kind}){value})"
        value = self.r.choice(CONSTANTS) if self.r.random() < 0.7 else self.r.getrandbits(31)
        if kind.endswith("long long") and self.r.random() < 0.3:
            return f"(({kind})0x{self.r.getrandbits(63):x}LL)"
        return f"(({kind}){'-' if self.r.random() < 0.3 else ''}{value})"

    def value(self, kind, names, depth):
        """An expression of type KIND from variables in NAMES."""
        r = self.r
        if depth <= 0 or r.random() < 0.15:
            fitting = [name for name, other in names if other == kind]
            if fitting and r.random() < 0.8:
                return r.choice(fitting)
            return self.constant(kind)
        a = self.value(kind, names, depth - 1)
        b = self.value(kind, names, depth - 1)
        choice = r.random()
        if choice < 0.12:
            other = r.choice(list(INTEGERS) + list(FLOATS))
            x, y = self.value(other, names, depth - 1), self.value(other, names, depth - 1)
            return f"({x} {r.choice(['<', '<=', '>', '>=', '==', '!='])} {y} ? {a} : {b})"
        if choice < 0.2:
            return self.converted(kind, names, depth)
        if choice < 0.28 and self.functions:
            name, result, parameters = r.choice(self.functions)
            passed = ", ".join(self.value(p, names, depth - 2) for p in parameters)
            return f"(({kind}){self.whole(kind, result, f'{name}({passed})')})"
        if kind in FLOATS:
            if choice < 0.33:
                name = r.choice(["floor", "ceil", "trunc", "sqrt", "fabs"])
                return f"(({kind}){name}({a}))"
            if choice < 0.36:
                return f"(({kind})fmod({a}, {b}))"
            return f"({a} {r.choice(['+', '-', '*', '/'])} {b})"
        bits = INTEGERS[kind][1]
        if choice < 0.42:
            return f"({a} {r.choice(['<<', '>>'])} ({b} & {bits - 1}))"
        if choice < 0.5:
            # Never zero and, for a signed type, never -1.
            return f"({a} {r.choice(['/', '%'])} (({b} & 1023) + 1))"
        if choice < 0.55:
            return r.choice([f"(-{a})", f"(~{a})", f"((unsigned char){a})", f"((short){a})",
                             f"((signed char){a})", f"(!{a})"])
        return f"({a} {r.choice(['+', '-', '*', '&', '|', '^'])} {b})"

    def whole(self, kind, source, text):
        """TEXT of type SOURCE, made to fit an integer when KIND is one."""
        if kind in FLOATS or source in INTEGERS:
            return text
        return f"small({text})"

    def converted(self, kind, names, depth):
        source = self.r.choice([k for k in list(INTEGERS) + list(FLOATS) if k != kind])
        return f"(({kind}){self.whole(kind, source, self.value(source, names, depth - 1))})"

    def function(self, number):
        r = self.r
        kinds = list(INTEGERS) + list(FLOATS)
        parameters = [r.choice(kinds) for _ in range(r.randrange(0, 6))]
        result = r.choice(kinds)
        names = [(f"p{k}", kind) for k, kind in enumerate(parameters)]
        lines = [f"static {result} f{number}(" +
                 (", ".join(f"{kind} {name}" for name, kind in names) or "void") + ") {"]
        for k in range(r.randrange(1, 5)):
            kind = r.choice(kinds)
            lines.append(f"  {kind} v{k} = {self.value(kind, names, 3)};")
            names.append((f"v{k}", kind))
        lines.append("  int i, j; unsigned char bytes[64]; double cells[8];")
        lines.append("  for (i = 0; i < 64; i++) bytes[i] = (unsigned char)(i * 5);")
        lines.append("  for (i = 0; i < 8; i++) cells[i] = i * 0.25;")
        loop = names + [("i", "int")]
        changed = [name for name in names if name[0].startswith("v")]
        lines.append(f"  for (i = 0; i < {r.randrange(1, 12)}; i++) {{")
        for _ in range(r.randrange(1, 4)):
            name, kind = r.choice(changed)
            lines.append(f"    {name} = {self.value(kind, loop, 3)};")
        if r.random() < 0.5:
            name, kind = r.choice(changed)
            lines.append(f"    for (j = 0; j < 4; j++) {{ if ({self.value('int', loop + [('j', 'int')], 2)}"
                         f" == 3) continue; {name} = {self.value(kind, loop + [('j', 'int')], 2)}; }}")
        lines.append(f"    bytes[({self.value('unsigned', loop, 2)}) & 63] ^= (unsigned char)"
                     f"{self.value('int', loop, 2)};")
        lines.append(f"    cells[({self.value('int', loop, 2)}) & 7] += {self.value('double', loop, 1)};")
        if r.random() < 0.3:
            lines.append(f"    if ({self.value('int', loop, 2)} > 1000) break;")
        lines.append("  }")
        lines.append("  for (i = 0; i < 64; i++) v0 += bytes[i];")
        lines.append("  for (i = 0; i < 8; i++) total += small(cells[i]);")
        lines.append(f"  return {self.value(result, names, 2)};\n}}")
        self.functions.append((f"f{number}", result, parameters))
        return "\n".join(lines)

    def text(self):
        bodies = [self.function(k) for k in range(self.r.randrange(2, 7))]
        calls = []
        for name, result, parameters in self.functions:
            for _ in range(4):
                passed = ", ".join(self.constant(p) for p in parameters)
                if result in FLOATS:
                    calls.append(f'  printf("{name} %d\\n", bits({name}({passed})));')
                else:
                    calls.append(f'  printf("{name} %llx\\n", (unsigned long long){name}({passed}));')
        return "\n".join([
            "#include <math.h>", "#include <stdio.h>", "#include <string.h>",
            "static double total;",
            "static double small(double x) { return x > -1e6 && x < 1e6 ? (x < 0 ? -x : x) : 12.5; }",
            "/* NaN counts as one value, whatever its bits are. */",
            "static int bits(double x) { unsigned long long b; if (x != x) return 7;",
            "  memcpy(&b, &x, 8); return (int)(b ^ (b >> 32)); }",
            *bodies, "int main(void) {", *calls,
            '  printf("%d\\n", bits(total));', "  return 0;", "}", ""])


class RandomValues:
    """One random JavaScript program whose variables hold values of any type."""

    LITERALS = ["0", "1", "2", "-1", "3.5", "-0", "NaN", "4294967296", "1e21", "true", "false", "null",
                "undefined", '""', '"a"', '"10"', '"length"', "[1, 2, 3]", "[]", "{ a: 1, b: 2 }", "{}"]
    BINARY = ["+", "+", "-", "*", "/", "%", "<", "<=", ">", ">=", "===", "!==", "==", "!=", "&", "|", "^",
              "<<", ">>", ">>>", "&&", "||"]

    def __init__(self, seed):
        self.r = random.Random(seed)
        self.functions = []

    def value(self, names, depth):
        r = self.r
        if depth <= 0 or r.random() < 0.12:
            return r.choice(names) if r.random() < 0.7 else f"({r.choice(self.LITERALS)})"
        a, b = self.value(names, depth - 1), self.value(names, depth - 1)
        choice = r.random()
        if choice < 0.5:
            return f"({a} {r.choice(self.BINARY)} {b})"
        if choice < 0.6:
            return f"({r.choice(['-', '!', '+', '~', 'typeof '])}{a})"
        if choice < 0.68:
            return f"({a} ? {b} : {self.value(names, depth - 1)})"
        if choice < 0.76:
            return f"shared.{r.choice('abc')}"
        if choice < 0.84:
            return f"list[{b}]"
        if choice < 0.9 and self.functions:
            name, count = r.choice(self.functions)
            passed = r.randrange(0, count + 1)
            return f"{name}({', '.join(self.value(names, depth - 2) for _ in range(passed))})"
        if choice < 0.95:
            return f"({a})?.length"
        return f"pick(() => {a}, {b})"

    def statements(self, names, depth, indent):
        r, lines = self.r, []
        for _ in range(r.randrange(2, 6)):
            kind, target = r.random(), r.choice([name for name in names if name[0] == "v"])
            if kind < 0.4 or depth <= 0:
                lines.append(f"{target} = cut({self.value(names, 3)});")
            elif kind < 0.5:
                lines.append(f"shared.{r.choice('abc')} = cut({self.value(names, 2)});")
            elif kind < 0.6:
                lines.append(f"list[{r.randrange(0, 6)}] = cut({self.value(names, 2)});")
            elif kind < 0.78:
                lines.append(f"if ({self.value(names, 2)}) {{")
                lines += self.statements(names, depth - 1, "  ")
                if r.random() < 0.5:
                    lines.append("} else {")
                    lines += self.statements(names, depth - 1, "  ")
                lines.append("}")
            elif kind < 0.9:
                counter = f"i{depth}"
                lines.append(f"for (let {counter} = 0; {counter} < {r.randrange(1, 9)}; {counter}++) {{")
                lines += self.statements(names + [counter], depth - 1, "  ")
                if r.random() < 0.3:
                    lines.append(f"  if ({self.value(names, 1)}) {r.choice(['break', 'continue'])};")
                lines.append("}")
            else:
                lines.append("try {")
                lines += self.statements(names, depth - 1, "  ")
                lines.append(f"}} catch (error) {{ {target} = error.name; }}")
        return [indent + line for line in lines]

    def text(self):
        r = self.r
        bodies = []
        for number in range(r.randrange(2, 6)):
            count = r.randrange(0, 4)
            names = [f"p{k}" for k in range(count)]
            parameters = ", ".join(f"{name}" for name in names)
            first = r.choice(names) if names else "1"
            lines = [f"function f{number}({parameters}) {{", f"  let v0 = {first}, v1 = {r.randrange(9)};"]
            if r.random() < 0.4:
                lines.append("  const hold = () => { v1 = cut(v1 + 1); return v0; }; hold();")
            lines += self.statements(names + ["v0", "v1"], 2, "  ")
            lines.append(f"  return cut({self.value(names + ['v0', 'v1'], 2)});\n}}")
            bodies.append("\n".join(lines))
            self.functions.append((f"f{number}", count))
        calls = []
        for name, count in self.functions:
            for _ in range(6):
                passed = ", ".join(r.choice(self.LITERALS) for _ in range(count))
                calls.append(f"show(() => {name}({passed}));")
        return "\n".join([
            "let shared = { a: 1, b: \"b\", c: null }, list = [1, 2.5, \"three\", null];",
            "/* Keeps texts and lists short. */",
            "function cut(value) {",
            "  if (typeof value === \"string\" && value.length > 12) return value.slice(0, 12);",
            "  return value; }",
            "function pick(run, other) { const got = run(); return got === undefined ? other : got; }",
            "function text(value) {",
            "  if (Object.is(value, -0)) return \"-0\";",
            "  return typeof value === \"object\" && value ? JSON.stringify(value) ?? \"none\" : typeof value === \"function\" ? \"function\" : String(value); }",
            "function show(run) {",
            "  try { console.log(text(run())); } catch (error) { console.log(error.name + \" \" + error.message); } }",
            *bodies, *calls, "console.log(text(shared), text(list));", ""])


def run(command, environment, folder, seconds=60):
    done = subprocess.run(command, env=environment, cwd=folder, capture_output=True, timeout=seconds)
    return done.returncode, done.stdout, done.stderr


def check(source, folder, environment, compiler):
    """Returns what went wrong with SOURCE, or None, and how many functions compiled."""
    image = folder / f"{source.stem}.zx"
    built = run([RUNNER, "build", source, "-o", image], environment, folder)
    if built[0]:
        return f"{source}: no image\n{built[2].decode()}", 0
    results = {"interpreted": run([RUNNER, "run", image], environment, folder)}
    compiled = 0
    for name in ["clang", "gpu"]:
        program = folder / f"{source.stem}-{name}"
        command = [compiler, "build", image, "--target", "native", "-o", program]
        built = run(command + (["--gpu"] if name == "gpu" else []), environment, folder, 180)
        if built[0]:
            return f"{source}: no program with {name}\n{built[2].decode()}", 0
        if name == "gpu":
            found = re.search(rb"machine code for (\d+) of", built[2])
            if not found:
                return f"{source}: the build does not say what the GPU compiled", 0
            compiled = int(found.group(1))
        results[name] = run([program], environment, folder)
        program.unlink()
    for left, right in [("interpreted", "clang"), ("interpreted", "gpu"), ("clang", "gpu")]:
        # Compiled functions leave no frame, and some errors in them name no line.
        first = [(*results[side][:2], message(results[side][2]) if left == "interpreted" else results[side][2])
                 for side in (left, right)]
        for what, x, y in zip(["exit status", "output", "errors"], *first):
            if x != y:
                return (f"{source}: {what} differs\n--- {left}\n{shown(x)}\n--- {right}\n{shown(y)}"), compiled
    return None, compiled


def message(errors):
    """The errors without the lines of the source that they name."""
    lines = errors.split(b"stack traceback:")[0].splitlines()
    return [re.sub(rb"^ziran: (\S+:\d+: )?", b"", line) for line in lines]


def shown(value):
    if isinstance(value, list):
        value = b"\n".join(value)
    return value.decode(errors="replace")[-3000:] if isinstance(value, bytes) else str(value)


def build_rules(folder):
    """The program that runs the shaders' rules on the processor."""
    core = subprocess.run(["make", "-s", "--eval", "print-core: ; @echo $(ZX_CORE)", "print-core"],
                          cwd=ROOT, check=True, capture_output=True, text=True).stdout.split()
    gpu = "src/compiler/gpu/"
    sources = [gpu + "tests/x86_rules.c", *(f"{gpu}{name}.c" for name in
               ("x86", "x86_dynamic", "x86_gpu", "x86_object", "device", "primitives")),
               *core, "src/zx/execute.c", "modules/json/host.c", "src/platform/posix/host.c"]
    program = folder / "x86_rules"
    compiler = shlex.split(os.environ.get("CC", "cc"))
    subprocess.run([*compiler, "-std=gnu11", "-O2", "-DZIRAN_NATIVE", "-Isrc", *sources, "-lm",
                    "-o", str(program)], cwd=ROOT, check=True)
    return program


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--random", type=int, default=24, help="how many random programs")
    parser.add_argument("--seed", type=int, default=1, help="the first random program")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--keep", type=Path, help="where to write the programs, to look at a failure")
    parser.add_argument("sources", nargs="*", type=Path, help="other programs instead")
    options = parser.parse_args()
    environment = dict(os.environ, ZIRAN_ROOT=str(ROOT))
    folder = options.keep or Path(tempfile.mkdtemp(prefix="ziran-gpu-x86-"))
    folder.mkdir(parents=True, exist_ok=True)
    sources = [path.resolve() for path in options.sources]
    if not sources:
        sources = sorted(path for path in FIXTURES.iterdir() if path.suffix in (".c", ".ts", ".lua", ".py", ".java"))
        for seed in range(options.seed, options.seed + options.random):
            source = folder / (f"random-{seed}.js" if seed % 2 else f"random-{seed}.c")
            source.write_text((RandomValues if seed % 2 else Random)(seed).text())
            sources.append(source)
    failures, compiled = [], 0
    with ThreadPoolExecutor(options.jobs) as pool:
        rules = pool.submit(build_rules, folder)
        for failure, count in pool.map(
                lambda source: check(source, folder, environment, options.compiler.resolve()), sources):
            compiled += count
            if failure:
                failures.append(failure)
        images = [folder / f"{source.stem}.zx" for source in sources]
        status, output, errors = run([rules.result(), *(path for path in images if path.exists())],
                                     environment, folder)
        if status:
            failures.append((output + errors).decode())
    if not options.keep:
        shutil.rmtree(folder)
    if failures:
        sys.exit("\n\n".join(failures[:5]) + f"\n\n{len(failures)} of {len(sources)} programs differ")
    print(f"{len(sources)} programs behave the same interpreted, with Clang and with the GPU, which "
          f"compiled {compiled} functions")


if __name__ == "__main__":
    main()
