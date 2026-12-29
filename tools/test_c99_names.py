#!/usr/bin/env python3
"""Compare large, colliding C99 scopes and shadowing with a native C oracle."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

from standalone import check_cc

ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / "build/ziran-compile"


def name_hash(name):
    # Match the 32-bit FNV-1a hash used by scope_lookup.h.
    result = 2166136261
    for byte in name.encode():
        result = ((result ^ byte) * 16777619) & ((1 << 32) - 1)
    return result


def main():
    collisions = []
    i = 0
    while len(collisions) < 40:
        name = f"cluster_{i}"
        if name_hash(name) & 4095 == 7:
            collisions.append(name)
        i += 1
    lines = ['#include <stddef.h>', '#include <stdio.h>',
             'struct Box { int tag; union { long word; struct { int x, y; }; }; int end; };', 'typedef int value_type;', 'int shared = 7;',
             'extern int shared;', 'int (sum)(int, int, int, int, int, int, int, int, int);',
             'int sum(a,b,c,d,e,f,g,h,i) int a,b,c,d,e,f,g,h,i; {',
             'return a+b+c+d+e+f+g+h+i; }']
    lines.extend(f'enum {{ constant_{i} = {i} }};' for i in range(800))
    lines.extend(f'typedef int type_{i};' for i in range(400))
    lines.extend(f'int global_{i} = {i};' for i in range(200))
    lines += ['int main(void) {', 'long total = 0;', 'value_type original = 11;',
              'int value_type = 3;', 'struct Box b = {.tag=1, .x=5, .y=7, .end=2};',
              'struct Box *p = &b; p->x++; total += b.x + p->y + b.end + sizeof(b) + offsetof(struct Box, y);',
              'struct Box other = {1, {19}, 4}; total += other.word + other.end;']
    lines.extend(f'type_{i % 400} local_{i} = {i};' for i in range(500))
    lines.extend(f'int {name} = {i};' for i, name in enumerate(collisions))
    lines.extend(f'total += constant_{i};' for i in range(800))
    lines.extend(f'total += global_{i};' for i in range(200))
    lines.extend(f'total += local_{i};' for i in range(500))
    lines.extend(f'total += {name};' for name in collisions)
    lines += ['{ typedef long value_type; value_type local_31 = 701;',
              '  { int value_type = 13; total += value_type + local_31; }',
              '  total += local_31; }',
              '{ extern int shared; total += shared; }',
              'total += original + value_type + local_31;',
              'printf("%ld %d\\n", total, sum(1,2,3,4,5,6,7,8,9));', 'return 0; }']
    with tempfile.TemporaryDirectory(prefix="c99-names-", dir=os.environ.get("TMPDIR")) as directory:
        scratch = Path(directory)
        source, image, native = scratch / "names.c", scratch / "names.zx", scratch / "native"
        source.write_text('\n'.join(lines) + '\n')
        subprocess.run([*check_cc(), "-std=c99", "-O2", str(source),
                        "-o", str(native)], check=True)
        expected = subprocess.check_output([str(native)], text=True)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=str(scratch / "cache"),
                   ZIRAN_COMPILER_PROFILE="1")
        result = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                env=env, capture_output=True, text=True, check=True)
        counters = {r["phase"]: r["count"] for r in json.loads(result.stderr)["records"]}
        assert counters["c99.names.lookups"] > 2000
        assert counters["c99.names.probes"] < counters["c99.names.lookups"] * 8, counters
        subprocess.run([str(COMPILER), "inspect", str(image)], env=env,
                       capture_output=True, check=True)
        actual = subprocess.check_output([str(COMPILER), "run", str(image)],
                                         env=dict(env, ZIRAN_COMPILER_PROFILE="0"), text=True)
        assert actual == expected, (actual, expected)
        saved = image.read_bytes()
        prefix = '\n'.join(f'typedef int type_{i};' for i in range(30)) + '\n'
        invalid = [('struct Bad { union { int x; }; int x; };', "duplicate member x"),
                   (prefix + 'int type_17;\n', "incompatible declarations"),
                   (prefix + 'int main(void) { int x; int x; return 0; }\n', "redeclaration of x"),
                   (prefix + 'int shared; static int shared;\n', "conflicting linkage"),
                   (prefix + 'int main(void) { int y = 7; { int x = y; } return x; }\n', "undeclared")]
        for text, diagnostic in invalid:
            source.write_text(text)
            failed = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                    env=env, capture_output=True, text=True)
            assert failed.returncode != 0 and diagnostic in failed.stderr, failed.stderr
            assert image.read_bytes() == saved
        # Two links per level would require 2**48 visits with path-only cycle detection.
        records = 'struct R0 { struct R0 *next; int value; };\n' + ''.join(
            f'struct R{i} {{ struct R{i-1} *left, *right; }};\n' for i in range(1, 49))
        source.write_text('#include <zx.h>\n' + records + 'int probe(struct R48 *);\n'
                          'int main(void) { zx_load("./peer.c"); return probe(0); }\n')
        peer = scratch / 'peer.c'
        for valid in (True, False):
            peer.write_text((records if valid else records.replace('int value', 'float value')) +
                            'int probe(struct R48 *p) { return p != 0; }\n')
            checked = subprocess.run([str(COMPILER), "build", str(source), "-o", str(image)],
                                     env=env, capture_output=True, text=True, timeout=20)
            if valid:
                assert checked.returncode == 0, checked.stderr
            else:
                assert checked.returncode and "incompatible declaration" in checked.stderr, checked.stderr
    print("C99 scope index: growth, 40 collisions, typedef/value shadowing, parameter order, externs and diagnostics passed")


if __name__ == "__main__":
    main()
