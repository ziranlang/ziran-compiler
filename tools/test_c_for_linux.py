#!/usr/bin/env python3
"""Check frontends/c99/machine.c: C for Linux on its way to machine code.

    python3 src/compiler/tools/test_c_for_linux.py                # programs, errors and random ones
    python3 src/compiler/tools/test_c_for_linux.py --layouts      # sizes and offsets, and all of Ziran's C
    python3 src/compiler/tools/test_c_for_linux.py --compiler     # ziran-compile, through the reader

The reader makes a unit of a C file, tools/machine_c.c writes that as C again and GCC
builds it. The program must print the same as one that GCC builds from the file itself.
Ziran's own machine code takes no part, so a difference is a mistake of the reader.

--layouts compares each size, offset, bit-field and enum value of the C files of
ziran-compile and of the system headers they include with GCC and with Clang.
--compiler builds ziran-compile that way and compares the images of a few programs.
"""

import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import shlex
import subprocess
import sys
import tempfile

from random_macros import RandomMacros

COMPILER = Path(__file__).resolve().parents[1]
ROOT = COMPILER.parents[1]
PROGRAMS = COMPILER / "frontends/c99/tests/linux"
READER = [COMPILER / name for name in (
    "frontends/c99/tests/machine_unit.c", "frontends/c99/machine.c", "tools/machine_c.c",
    "machine/unit.c", "frontends/c99/lexer.c", "frontends/c99/parser.c",
    "frontends/c99/preproc.c", "frontends/c99/types.c", "core/arena.c", "core/diagnostics.c")]
READER += [ROOT / "src/platform/files.c", ROOT / "src/platform/posix/files.c"]
SANITIZE = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover", "-fno-omit-frame-pointer"]
# What tools/machine_c.h asks for.
DIRECT = "-std=gnu11 -w -fwrapv -fno-strict-aliasing -ffp-contract=off".split()
# The machine code's square root is the processor's, which leaves errno alone.
WRITTEN = [*DIRECT, "-fno-math-errno"]
IMAGES = ["examples/hello-world/main.c", "examples/python-libs/main.c", "examples/react/main.tsx"]

# Programs that must stop, and a part of the message.
WRONG = {
    "int main(void) { __asm__(\"nop\"); return 0; }": "assembler is not supported",
    "int main(void) { int a = 1, b = 2; __asm__(\"\" : \"=r\"(a), \"=r\"(b) : \"0\"(b), \"1\"(a)); }": "several",
    "int f(int n) { struct { char a[n]; } s; return sizeof s; } int main(void) { return f(1); }": "member a is",
    "struct s { int a; } __attribute__((unheard_of)); int main(void) { return 0; }": "unheard_of",
    "int f(int); int main(void) { return f(1, 2); }": "too many arguments",
    "int f(int); int main(void) { return f(); }": "too few arguments",
    "struct s; int main(void) { return sizeof(struct s); }": "size of struct s is not known",
    "int main(void) { long double x = 1; return x * 2; }": "long double is not supported",
    "int x = 1; int y = x; int main(void) { return y; }": "not constant",
    "int main(void) { switch (1) { case 1: case 1: return 0; } }": "two cases for 1",
    "struct a { int x; } a; struct b { int x; } b; int main(void) { a = b; return 0; }": "another type",
    "#include \"absent.h\"\n": "cannot find included file absent.h",
    "#pragma pack(1)\nstruct s { char a; int b; };\n": "#pragma pack is not supported",
    "#define PACK(n) _Pragma(#n)\nPACK(pack(1))\nstruct s { char a; int b; };\n": "#pragma pack is not supported",
    "struct s { char a[1ul << 62]; };\n": "too large",
    "__attribute__((aligned(64))) int f(void) { return 1; }\n": "alignment of a function",
    "#pragma push_macro(a)\n": "needs the name of a macro",
    "struct __attribute__((packed)) s { int a : 3; }; int main(void) { return 0; }": "bit-field",
    "_Static_assert(sizeof(long) == 4, \"long\"); int main(void) { return 0; }": "long",
    "int main(void) { goto away; }": "label away",
    "typedef double pair __attribute__((vector_size(32))); pair p;": "",
    "int main(void) { double d = 1; int *p = d; return !p; }": "do not convert",
}

# Each function reads or writes one object. Whether that access may touch an object of
# another type stands behind it, for the compiler's improvements that depend on types.
ALIASES = """
union u { double d; long l; int i[4]; struct { short s; int t; } in; } *u;
struct s { int a; union { float f; int g; struct { int h; } deep; }; int b : 3; char c; long l; } *s;
typedef unsigned char byte;
int plain(int *p) { return *p; } /* 0 */
long word(long *p) { return p[3]; } /* 0 */
float number(float *p) { return *p; } /* 0 */
void *pointer(void **p) { return *p; } /* 0 */
_Bool truth(_Bool *p) { return *p; } /* 0 */
int text(const char *p) { return p[1]; } /* 1 */
int bytes(byte *p) { return *p; } /* 1 */
void write_byte(signed char *p) { *p = 1; } /* 1 */
long member(struct s *p) { return p->l; } /* 0 */
int first(struct s *p) { return p->a; } /* 0 */
int text_member(struct s *p) { return p->c; } /* 1 */
int bits(struct s *p) { return p->b; } /* 1 */
int promoted(struct s *p) { return p->g; } /* 1 */
int deep(struct s *p) { return p->deep.h; } /* 1 */
void promoted_store(struct s *p, float f) { p->f = f; } /* 1 */
long in_union(union u *p) { return p->l; } /* 1 */
int element(union u *p, int k) { return p->i[k]; } /* 1 */
int nested(union u *p) { return p->in.t; } /* 1 */
int nested_array(union u *p) { return *(p->i + 2); } /* 1 */
int by_value(union u *p, int k) { return (k ? p[0] : p[1]).in.s; } /* 1 */
int through_member(int **p) { return (*p)[2]; } /* 0 0 */
"""

# The two compilers and the reader name what belongs to the compiler differently.
OWN_NAMES = ("__max_align", "__val", "_Value")


def run(arguments, **options):
    return subprocess.run([str(a) for a in arguments], capture_output=True, text=True, **options)


def build_reader(program, flags, jobs):
    def compile_one(source):
        result = f"{program}-{source.parent.name}-{source.stem}.o"
        strict = ["-Wall", "-Wextra", "-Werror"] if source in READER[:2] else ["-w"]
        subprocess.run(["cc", "-std=gnu11", "-O1", *strict, "-DZIRAN_NATIVE", f"-I{ROOT / 'src'}", *flags,
                        "-c", source, "-o", result], check=True)
        return result

    with ThreadPoolExecutor(jobs) as pool:
        objects = list(pool.map(compile_one, READER))
    subprocess.run(["cc", *flags, *objects, "-lm", "-o", program], check=True)


def compiler_files():
    """The C files of ziran-compile and its options, from the Makefile."""
    listing = run(["make", "-n", "-B", "FTLC=1", "build/ziran-compile"], cwd=ROOT, check=True).stdout
    line = [text for text in listing.replace("\\\n", " ").split("\n")
            if "build-steady.sh" in text and "driver/main.c" in text][-1]
    words = shlex.split(line[line.index("sh tools/build-steady.sh"):])
    # In front of the last -- are the files that a build depends on.
    words = words[len(words) - words[::-1].index("--"):]
    options = []
    for word in words:
        if word.startswith("-D") or word.startswith("-I"):
            options += [word[:2], word[2:]]
    return sorted({word for word in words if word.endswith(".c")}), options


def through_reader(reader, source, options, name, level="-O1"):
    """Build an object of SOURCE from what the reader made of it. Returns an error text."""
    with open(f"{name}.c", "w") as out:
        made = subprocess.run([reader, "--c", ROOT, source, *options], cwd=ROOT, stdout=out,
                              stderr=subprocess.PIPE, text=True)
    if made.returncode:
        return made.stderr.strip()[:2000] or f"the reader stopped with {made.returncode}"
    built = run(["cc", *WRITTEN, level, "-c", f"{name}.c", "-o", f"{name}.o"])
    return built.stderr[:2000] if built.returncode else None


def same_output(reader, source, folder):
    """Compare the program of the reader with GCC's. Returns an error text."""
    name = f"{folder}/made-{Path(source).stem}"
    built = run(["cc", *DIRECT, "-O1", source, "-o", f"{name}-direct", "-lm", "-pthread"])
    if built.returncode:
        return f"GCC: {built.stderr[:1000]}"
    expected = run([f"{name}-direct"], timeout=20)
    for level in ("-O0", "-O2"):
        wrong = through_reader(reader, source, [], name, level)
        if wrong:
            return wrong
        linked = run(["cc", f"{name}.o", "-o", name, "-lm", "-pthread"])
        if linked.returncode:
            return linked.stderr[:1000]
        got = run([name], timeout=20)
        if (got.stdout, got.returncode) != (expected.stdout, expected.returncode):
            for a, b in zip(expected.stdout.split("\n"), got.stdout.split("\n")):
                if a != b:
                    return f"{level}: expected {a!r}, got {b!r}"
            return f"{level}: code {got.returncode} instead of {expected.returncode}"
    return None


def wrong_program(reader, item, folder):
    index, (text, message) = item
    path = Path(folder) / f"wrong{index}.c"
    path.write_text(text)
    made = run([reader, "--c", ROOT, path])
    if made.returncode != 1 or message not in made.stderr or "Sanitizer" in made.stderr:
        return f"{text!r}: expected an error with {message!r}, got {made.returncode}: {made.stderr[:300]}"
    return None


def aliases(reader, folder):
    """Compare ALIASES with what the reader says of each access. Returns an error text."""
    lines = ALIASES.split("\n")
    path = Path(folder) / "aliases.c"
    forced = Path(folder) / "forced.c"
    path.write_text(ALIASES)
    forced.write_text(ALIASES + "typedef int __attribute__((may_alias)) other_int;\n")
    for source, options, always in ((path, [], 0), (path, ["-fno-strict-aliasing", ""], 1), (forced, [], 1)):
        made = run([reader, "--aliases", ROOT, source, *options])
        if made.returncode:
            return made.stderr[:500]
        found = defaultdict(list)
        for line in made.stdout.split("\n")[:-1]:
            number, _, flag = line.split()
            found[int(number)].append(flag)
        for number, line in enumerate(lines, 1):
            if "*/" in line:
                wanted = line.split("/*")[1].split("*/")[0].split()
                wanted = ["1"] * len(wanted) if always else wanted
                if found[number] != wanted:
                    return f"{line} but the reader says {found[number]} {options}"
    return None


class RandomProgram:
    """A program without undefined behaviour, apart from overflow, which -fwrapv defines."""
    TYPES = ["signed char", "unsigned char", "short", "unsigned short", "int", "unsigned", "long",
             "unsigned long", "_Bool", "long long", "enum e", "float", "double"]

    def __init__(self, seed):
        self.random = random.Random(seed)
        self.names, self.floats = [], set()
        self.loops = 0

    def constant(self):
        kind = self.random.randrange(5)
        if kind == 0:
            return str(self.random.randrange(-20, 20))
        if kind == 1:
            return self.random.choice(["0x7fffffff", "0x80000000", "-0x7fffffffl", "255", "65536", "1ul", "-1l"])
        if kind == 2:
            return f"{self.random.getrandbits(63)}ul"
        if kind == 3:
            return f"(-{self.random.getrandbits(31)})"
        return f"'{self.random.choice('aZ09')}'"

    def place(self):
        r = self.random.randrange(6)
        if r < 3:
            return self.random.choice(self.names)
        if r == 3:
            return f"s.{self.random.choice('abcdefgh')}"
        if r == 4:
            return f"p->{self.random.choice('abcdefgh')}"
        return f"t[{self.random.randrange(8)}]"

    def is_float(self, place):
        return place in self.floats

    def integer(self, depth):
        """An integer expression."""
        r = self.random.randrange(16) if depth > 0 else self.random.randrange(4)
        if r < 2:
            return self.constant()
        if r < 4:
            place = self.place()
            if place.endswith((".c", ">c")):
                return f"((long){place})"  # GCC calculates in the 44 bits of the member.
            return f"whole({place})" if self.is_float(place) else place
        a = self.integer(depth - 1)
        if r == 4:
            return f"({self.random.choice(['-', '~', '!', '+'])} {a})"
        if r == 5:
            return f"(({self.random.choice(self.TYPES[:-2])}){a})"
        if r == 6:
            return f"({a} ? {self.integer(depth - 1)} : {self.integer(depth - 1)})"
        if r == 7:
            return f"({a} {self.random.choice(['&&', '||'])} {self.integer(depth - 1)})"
        if r == 8:
            return f"(whole({self.number(depth - 1)}) {self.random.choice(['+', '^'])} {a})"
        if r == 9:
            return f"({self.number(depth - 1)} {self.random.choice(['<', '>=', '==', '!='])} {self.number(depth - 1)})"
        b = self.integer(depth - 1)
        if r == 10:
            return f"({a} {self.random.choice(['<<', '>>'])} ({b} & 31))"
        if r == 11:
            return f"quotient({a}, {b}, {self.random.randrange(4)})"
        if r == 12:
            return f"call{self.random.randrange(3)}({a}, {b}, {self.random.randrange(100)})"
        if r == 13:
            return f"({a} {self.random.choice(['<', '>', '<=', '>=', '==', '!='])} {b})"
        return f"({a} {self.random.choice(['+', '-', '*', '&', '|', '^'])} {b})"

    def number(self, depth):
        r = self.random.randrange(6) if depth > 0 else self.random.randrange(2)
        if r == 0:
            return f"{self.random.randrange(-1000, 1000) / 8}"
        if r == 1:
            return f"((double){self.integer(0)})"
        if r == 2:
            return f"((float){self.number(depth - 1)})"
        if r == 3:
            return f"(- {self.number(depth - 1)})"
        return f"({self.number(depth - 1)} {self.random.choice(['+', '-', '*'])} {self.number(depth - 1)})"

    def statement(self, depth, inside):
        r = self.random.randrange(12 if depth > 0 else 5)
        place = self.place()
        if r < 3:
            if self.is_float(place):
                return f"{place} = {self.number(2)};"
            return f"{place} {self.random.choice(['=', '+=', '-=', '^=', '|=', '&=', '*='])} {self.integer(3)};"
        if r == 3:
            return f"{place}{self.random.choice(['++', '--'])};" if place != "flag" else "flag = !flag;"
        if r == 4:
            if self.is_float(place):
                return f"note(whole({place}));"
            return f"note({self.random.choice(['', '++', '--'])}{place});" if place != "flag" else "note(flag);"
        inner = [self.statement(depth - 1, inside) for _ in range(self.random.randrange(1, 4))]
        if r < 7:
            other = f" else {{ {self.statement(depth - 1, inside)} }}" if r == 6 else ""
            return f"if ({self.integer(2)}) {{ {' '.join(inner)} }}{other}"
        if r == 7 and inside:
            return f"if ({self.integer(1)}) {self.random.choice(['break', 'continue'])};"
        if r == 8:
            cases = "".join(f"case {n}: {self.statement(depth - 1, False)} "
                            f"{self.random.choice(['break;', '', 'note(1); break;'])} "
                            for n in self.random.sample(range(-3, 9), 4))
            return f"switch ({self.integer(2)} & 7) {{ {cases} default: note(9); }}"
        self.loops += 1
        i = f"i{self.loops}"
        inner = [self.statement(depth - 1, True) for _ in range(self.random.randrange(1, 4))]
        if r < 10:
            return f"for (int {i} = 0; {i} < {self.random.randrange(1, 9)}; {i}++) {{ {' '.join(inner)} }}"
        return f"{{ int {i} = {self.random.randrange(1, 6)}; do {{ {' '.join(inner)} }} while (--{i} > 0); }}"

    def text(self):
        lines = []
        for number, kind in enumerate(self.TYPES):
            name = "flag" if kind == "_Bool" else f"v{number}"
            self.names.append(name)
            if kind in ("float", "double"):
                self.floats.add(name)
            where = "static " if self.random.randrange(3) == 0 else ""
            take = f" {kind} *a{number} = &{name}; note(*a{number} != 0);" if self.random.randrange(3) == 0 else ""
            lines.append(f"  {where}{kind} {name} = {self.random.randrange(-9, 99)};{take}")
        self.names.remove("flag")
        lines += [f"  {self.statement(3, False)}" for _ in range(12)]
        shown = "".join(f"  note({n});\n" for n in self.names if n not in self.floats)
        shown += "".join(f"  note({field});\n" for field in [f"s.{c}" for c in "abcdefgh"])
        return """#include <stdio.h>
enum e { E0 = -4, E1 };
struct s { int a : 5; unsigned b : 7; long c : 44; unsigned long d; signed char e; unsigned f : 1; short g : 13; unsigned short h; };
static unsigned long total;
static void note(long n) { total = total * 31 + (unsigned long)n; }
static long whole(double d) { return d > -1e18 && d < 1e18 ? (long)d : 3; }
static long quotient(long a, long b, int how) {
  if (!b || b == -1) return a;
  switch (how) {
  case 0: return a / b;
  case 1: return a % b;
  case 2: return (long)((unsigned long)a / (unsigned long)b);
  default: return (int)b == 0 || (int)b == -1 ? 0 : (int)a / (int)b + (int)((unsigned)a % (unsigned)b);
  }
}
static signed char call0(long a, int b, short c) { return a + b * c; }
static unsigned short call1(unsigned char a, long b, unsigned c) { return a ^ b ^ c; }
static struct s made(struct s s, int by) { s.a += by; s.d -= by; return s; }
static int call2(int a, unsigned b, int c) { struct s s = {a, b, c, 4, 5}; s = made(s, c); return s.a + s.b * s.c + s.d; }
int main(void) {
  struct s s = {1, 2, 3, 4, 5, 1, 7, 8}, other = {-1, 2, -3, 4, -5, 1, -7, 8}, *p = &other;
  int t[8] = {3, 1, 4, 1, 5, 9, 2, 6};
""" + "\n".join(lines) + "\n" + shown + """  s = made(other, t[3]);
  for (int i = 0; i < 8; i++) note(t[i]);
  note(s.a); note(s.c);
  printf("%lx\\n", total);
  return 0;
}
"""


def layouts(reader, folder, jobs):
    files, options = compiler_files()
    flags = [a + b for a, b in zip(options[::2], options[1::2])]

    def one(source):
        name = f"{folder}/{source.replace('/', '-')}"
        made = run([reader, "--layouts", ROOT, source, *options], cwd=ROOT)
        if made.returncode:
            return 0, [("reader", made.stderr.strip()[:300])]
        lines = [line for line in made.stdout.split("\n") if not any(own in line for own in OWN_NAMES)]
        Path(f"{name}.c").write_text(f'#include "{ROOT / source}"\n' + "\n".join(lines))
        wrong = []
        for compiler in ("gcc", "clang"):
            limit = "-ferror-limit=0" if compiler == "clang" else "-fmax-errors=0"
            built = run([compiler, "-std=gnu11", "-w", "-O0", limit, *flags, "-c", f"{name}.c",
                         "-o", f"{name}.{compiler}.o"], cwd=ROOT)
            if built.returncode:
                wrong += [(compiler, line.split("error: ")[1]) for line in built.stderr.split("\n")
                          if "error: " in line]
        return sum("_Static_assert" in line or "constructor" in line for line in lines), wrong

    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(one, files))
    seen = defaultdict(list)
    for source, (_, wrong) in zip(files, results):
        for item in wrong:
            seen[item].append(source)
    # These differ because the files say so for GCC, not because of the reader.
    known = {"ZxStep": "a field for GCC only", "Dl_serinfo.dls_serpath": "an array [1] instead of [0]"}
    wrong = [item for item in seen if not any(name in item[1] for name in known)]
    for compiler, text in wrong:
        print(f"{compiler}: {text} in {', '.join(seen[compiler, text][:3])}", file=sys.stderr)
    # Bit-fields are checked by code that runs before main.
    broken = {source for item, sources in seen.items() for source in sources}
    for compiler in ("gcc", "clang"):
        for source in files:
            if source in broken:
                continue
            obj = f"{folder}/{source.replace('/', '-')}.{compiler}.o"
            if run(["objcopy", "--weaken", "--redefine-sym", "main=other_main", obj]).returncode:
                wrong.append(obj)
        objects = [f"{folder}/{s.replace('/', '-')}.{compiler}.o" for s in files if s not in broken]
        start = Path(f"{folder}/start.c")
        start.write_text("int main(void) { return 0; }\n")
        program = f"{folder}/bits-{compiler}"
        linked = run([compiler, start, *objects, "-Wl,--unresolved-symbols=ignore-all", "-no-pie", "-lm", "-o",
                      program])
        done = linked if linked.returncode else run([program])
        if done.returncode:
            wrong.append((compiler, done.stderr[-600:] + done.stdout[-600:]))
            print(wrong[-1], file=sys.stderr)
    print(f"{sum(count for count, _ in results)} sizes, offsets and values of {len(files)} files agree"
          if not wrong else f"{len(wrong)} differences")
    return not wrong


def whole_compiler(reader, folder, jobs, reference):
    files, options = compiler_files()

    def one(source):
        return through_reader(reader, source, options, f"{folder}/{source.replace('/', '-')}")

    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(one, files))
    stopped = [(source, wrong) for source, wrong in zip(files, results) if wrong]
    for source, wrong in stopped:
        print(f"{source}: {wrong}", file=sys.stderr)
    if stopped:
        print(f"{len(stopped)} of {len(files)} files stop")
        return False
    compiler = f"{folder}/ziran-compile"
    linked = run(["cc", *[f"{folder}/{s.replace('/', '-')}.o" for s in files], "-lm", "-o", compiler])
    if linked.returncode:
        print(linked.stderr[:3000], file=sys.stderr)
        return False
    good = True
    for source in IMAGES:
        images = []
        for name, program in (("reference", reference), ("made", compiler)):
            image = f"{folder}/{name}.zx"
            cache = f"{folder}/cache-{name}"
            made = run([program, "build", source, "--target", "zx", "-o", image], cwd=ROOT,
                       env=dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=cache))
            images.append(Path(image).read_bytes() if not made.returncode else made.stderr)
        same = images[0] == images[1] and isinstance(images[0], bytes)
        good &= same
        print(f"{source}: {'the same image' if same else 'another image or an error ' + str(images[1])[:300]}")
    return good


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--layouts", action="store_true")
    parser.add_argument("--compiler", action="store_true")
    parser.add_argument("--reference", default=str(ROOT / "build/ziran-compile"),
                        help="the ziran-compile that --compiler compares with")
    parser.add_argument("--first", type=int, default=1, help="seed of the first random program")
    parser.add_argument("--count", type=int, default=60, help="number of random programs")
    parser.add_argument("--fast", action="store_true", help="build the reader without memory checks")
    parser.add_argument("--jobs", type=int, default=6)
    options = parser.parse_args()
    good = True
    with tempfile.TemporaryDirectory(prefix="c-for-linux-") as folder:
        reader = f"{folder}/reader"
        whole = options.layouts or options.compiler
        build_reader(reader, [] if whole or options.fast else SANITIZE, options.jobs)
        if options.layouts:
            good &= layouts(reader, folder, options.jobs)
        if options.compiler:
            good &= whole_compiler(reader, folder, options.jobs, options.reference)
        if whole:
            return 0 if good else 1
        os.environ["ASAN_OPTIONS"] = "detect_leaks=1"
        programs = sorted(PROGRAMS.glob("*.c"))
        seeds = range(options.first, options.first + options.count)
        for kind, make in (("random", RandomProgram), ("macros", RandomMacros)):
            for seed in seeds:
                path = Path(folder) / f"{kind}{seed}.c"
                path.write_text(make(seed).text())
                programs.append(path)
        with ThreadPoolExecutor(options.jobs) as pool:
            results = list(pool.map(lambda path: same_output(reader, path, folder), programs))
            errors = list(pool.map(lambda item: wrong_program(reader, item, folder), enumerate(WRONG.items())))
        errors.append(aliases(reader, folder))
        for path, wrong in zip(programs, results):
            if wrong:
                print(f"{path.stem}: {wrong}", file=sys.stderr)
        for wrong in filter(None, errors):
            print(wrong, file=sys.stderr)
        bad = sum(map(bool, results)) + sum(map(bool, errors))
        print(f"{len(programs)} programs and {len(errors)} other checks, {bad} wrong")
        return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
