#!/usr/bin/env python3
"""Compare macro table growth, collisions and mutation with the native C oracle."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

from standalone import check_cc

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / "build/ziran-compile"


def name_hash(name):
    result = 14695981039346656037
    for byte in name.encode():
        result = ((result ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return result


def main():
    collisions = []
    number = 0
    while len(collisions) < 40:
        name = f"collision_{number}"
        if name_hash(name) & 4095 == 7:
            collisions.append(name)
        number += 1
    lines = ["#include <stdio.h>", "#include <stdint.h>",
             "#if UINT64_C(18446744073709551615) != UINT64_MAX",
             "#error wrong pasted integer", "#endif", "#define CAT_(a,b) a##b", "#define CAT(a,b) CAT_(a,b)",
             "#define APPLY(f,x) f(x)", "#define TWICE(x) ((x)+(x))",
             "#define SELECT(test,yes,default) ((test) ? (yes) : (default))",
             "#define JOIN(case,default) case##default",
             "#define SPELL(while) #while",
             "static int JOIN(prefix_, data[]) = { 3, 7 };",
             "#define SELF SELF", "#define LEFT RIGHT", "#define RIGHT LEFT"]
    # Replacements exercise each token payload, including the difference
    # between a decoded literal and its original spelling under #.
    lines += [r"#define QUOTED '\x41'", "#define EMPTY", "#define HALF 0.5",
              "#define PAIR (QUOTED + QUOTED)", "#if QUOTED != 65 || PAIR != 130",
              "#error wrong character in a conditional", "#endif"]
    lines.extend(f"#define value_{i} {i}" for i in range(1400))
    lines.extend(f"#define {name} {i + 5000}" for i, name in enumerate(collisions))
    # Remove the head, interior and tail of one deliberately colliding chain.
    for i in [0, 19, 39]:
        lines += [f"#undef {collisions[i]}", f"#if defined({collisions[i]})",
                  "#error removed name remains present", "#endif",
                  f"#define {collisions[i]} {i + 7000}"]
    for i in range(0, 1400, 7):
        lines += [f"#undef value_{i}", f"#define value_{i} {i + 10000}"]
    lines += ["#define CHANGE 3", "enum { before = CHANGE };", "#undef CHANGE",
              "#define CHANGE 17", "enum { after = CHANGE };",
              "#undef UNKNOWN", "#if defined(UNKNOWN) || !defined(__STDC__)",
              "#error invalid defined result", "#endif",
              "int main(void) {", "int SELF = 11, LEFT = 13;", "long sum = (int)(UINT64_C(14695981039346656037) & 255);"]
    lines += ["sum += SELECT(0, 9, 42) + JOIN(value_, 2) + SPELL(word)[0] + prefix_data[1];"]
    lines += [r"sum += EMPTY PAIR + (int)(HALF * 10) + SPELL('\x41')[1];",
              r'sum += SPELL("a\n")[2] + SPELL(1.25)[1] + SPELL(123)[2];']
    lines.extend(f"sum += value_{i};" for i in range(1400))
    lines.extend(f"sum += {name};" for name in collisions)
    lines += ['printf("%ld %d %d %d %d %d\\n", sum, before, after,',
              '       APPLY(TWICE, CAT(value_, 31)), SELF, LEFT);', "return 0; }"]
    with tempfile.TemporaryDirectory(prefix="c99-macros-", dir=os.environ.get("TMPDIR")) as directory:
        scratch = Path(directory)
        source = scratch / "macros.c"
        source.write_text("\n".join(lines) + "\n")
        native, image = scratch / "native", scratch / "macros.zx"
        subprocess.run([*check_cc(), "-std=c99", "-O2", str(source),
                        "-o", str(native)], check=True)
        expected = subprocess.check_output([str(native)], text=True)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=str(scratch / "cache"),
                   ZIRAN_COMPILER_PROFILE="1")
        result = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                env=env, capture_output=True, text=True, check=True)
        counters = {r["phase"]: r["count"] for r in json.loads(result.stderr)["records"]}
        assert counters["c99.macro.lookups"] > 1400
        assert counters["c99.macro.probes"] < counters["c99.macro.lookups"] * 8
        subprocess.run([str(COMPILER), "inspect", str(image)], env=env,
                       capture_output=True, check=True)
        actual = subprocess.check_output([str(COMPILER), "run", str(image)],
                                         env=dict(env, ZIRAN_COMPILER_PROFILE="0"), text=True)
        assert actual == expected, (actual, expected)
        # Raw tokens preceding a possible macro can be emitted immediately.
        # Keep the invocation itself pending across the return from an include.
        (scratch / "start.h").write_text("enum { answer = SUM(19,\n")
        source.write_text('''#define SUM(a,b) ((a)+(b))
#include "start.h"
23) };
#define x 11
#define a1 31
int main(void) { return answer != x + a1; }
''')
        crossing = scratch / "crossing.zx"
        subprocess.run([COMPILER, "build", source, "-o", crossing], cwd=ROOT,
                       env=dict(env, ZIRAN_COMPILER_PROFILE="0"), check=True)
        subprocess.run([COMPILER, "run", crossing], cwd=ROOT,
                       env=dict(env, ZIRAN_COMPILER_PROFILE="0"), check=True)
        saved = image.read_bytes()
        source.write_text("#define __STDC__ 0\nint main(void) { return 0; }\n")
        rejected = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                  env=env, capture_output=True, text=True)
        assert rejected.returncode != 0 and "cannot redefine predefined macro __STDC__" in rejected.stderr
        assert image.read_bytes() == saved
    print("C99 macro index: growth, 40 collisions, undef/redefine, recursive/nested expansion and failure publication passed")


if __name__ == "__main__":
    main()
