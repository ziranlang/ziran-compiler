#!/usr/bin/env python3
"""Check profiling's nesting, failed scopes, quiet path and image equivalence."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from standalone import check_cc


ROOT = Path(__file__).resolve().parents[3]
COMPILER = ROOT / "build/ziran-compile"


def report(stderr):
    reports = [json.loads(line) for line in stderr.splitlines()
               if line.startswith('{"compiler_profile":')]
    assert len(reports) == 1, stderr
    result = reports[0]
    assert result["compiler_profile"] == 1
    assert result["elapsed_ns"] > 0
    assert result["unscoped_ns"] >= 0
    assert sum(r["self_ns"] for r in result["records"]) + result["unscoped_ns"] == result["elapsed_ns"]
    for record in result["records"]:
        assert 0 <= record["self_ns"] <= record["inclusive_ns"] <= result["elapsed_ns"]
    return result


def check_records(temporary, env):
    # Simulate a recoverable diagnostic longjmp, then leave its still-live
    # ancestor. The report marks the abandoned child rather than using it.
    fixture = temporary / "unwind.c"
    fixture.write_text(r'''
#include "profile.h"
#include <setjmp.h>
#include <stdio.h>
int main(void) {
  jmp_buf jump;
  CompilerProfile outer, child;
  compiler_profile_enter(&outer, "outer", "quoted\"\npath");
  if (!setjmp(jump)) {
    compiler_profile_enter(&child, "child", "");
    CompilerProfile item;
    char module[32];
    for (int pass = 0; pass < 2; pass++) {
      for (int i = 0; i < 4096; i++) {
        int id = pass ? 4095 - i : i;
        snprintf(module, sizeof module, "path/%d", id);
        compiler_profile_enter(&item, "phase", module);
        compiler_profile_leave(&item);
        compiler_profile_leave(&item);
        compiler_profile_count(module, id + 1);
      }
      /* These module strings collide for the same phase in the 32-bit index. */
      compiler_profile_enter(&item, "phase", "module-d1dbb6db");
      compiler_profile_leave(&item);
      compiler_profile_enter(&item, "phase", "module-30f3a068");
      compiler_profile_leave(&item);
    }
    compiler_profile_count("child", 3);
    longjmp(jump, 1);
  }
  compiler_profile_leave(&outer);
  compiler_profile_count("items", 7);
  return 0;
}
''')
    executable = temporary / "unwind"
    subprocess.run([*check_cc(), "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", str(ROOT / "src/compiler/core"), str(fixture),
                    str(ROOT / "src/compiler/core/profile.c"), "-o", str(executable)], check=True)
    quiet = subprocess.run([str(executable)], env=env, capture_output=True, check=True)
    assert not quiet.stderr and not quiet.stdout
    done = subprocess.run([str(executable)], env=dict(env, ZIRAN_COMPILER_PROFILE="1"),
                          capture_output=True, text=True, check=True)
    result = report(done.stderr)
    assert result["incomplete"] and result["abandoned_scopes"] == 1
    expected = [("outer", 'quoted"\npath', 1, 0), ("child", "", 1, 3)]
    for i in range(4096):
        expected.extend([("phase", f"path/{i}", 2, 0), (f"path/{i}", "", 0, 2 * (i + 1))])
    expected.extend([("phase", "module-d1dbb6db", 2, 0), ("phase", "module-30f3a068", 2, 0),
                     ("items", "", 0, 7)])
    assert [(r["phase"], r["module"], r["calls"], r["count"]) for r in result["records"]] == expected


def main():
    with tempfile.TemporaryDirectory(prefix="compiler-profile-", dir=os.environ.get("TMPDIR")) as folder:
        temporary = Path(folder)
        env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=str(temporary / "cache"),
                   ZIRAN_COMPILER_PROFILE="0")
        cases = ["hello-world/main.ts", "hello-world/main.js", "hello-world/main.java",
                 "lua-total/main.lua", "lua-total/main.py",
                 "react/main.tsx", "react/main.c"]
        for i, case in enumerate(cases):
            source = ROOT / "examples" / case
            plain, measured = temporary / f"plain{i}.zx", temporary / f"profile{i}.zx"
            command = [str(COMPILER), "build", str(source), "--target", "zx", "-o"]
            baseline = subprocess.run(command + [str(plain)], env=env, capture_output=True, text=True, check=True)
            assert baseline.stderr == "", baseline.stderr
            profile = subprocess.run(command + [str(measured)], env=dict(env, ZIRAN_COMPILER_PROFILE="1"),
                                     capture_output=True, text=True, check=True)
            result = report(profile.stderr)
            assert not result["incomplete"] and result["abandoned_scopes"] == 0
            assert plain.read_bytes() == measured.read_bytes(), case
            phases = {r["phase"] for r in result["records"]}
            assert {"types.accessors", "types.held", "types.operators", "types.parents"} <= phases
            assert {"source", "setup", "discovery", "types", "link", "encode", "publish"} <= phases
            if case.startswith("react/"):
                assert {"c99.lex", "c99.preprocess", "c99.parse", "c99.prepare", "c99.lower"} <= phases
                counter = next(r for r in result["records"] if r["phase"] == "c99.modules.parsed")
                assert counter["count"] > 10
            subprocess.run([str(COMPILER), "inspect", str(measured)], env=env,
                           capture_output=True, check=True)

        # Discovery adds modules at the head of a registry. A shared dependency
        # must still be checked and lowered once, before both importers.
        graph = {
            "leaf.ts": "export const seed = 21;",
            "left.ts": 'import { seed } from "./leaf"; export const left = seed + 1;',
            "right.ts": 'import { seed } from "./leaf"; export const right = seed - 1;',
            "entry.ts": ('import { left } from "./left"; import { right } from "./right"; '
                         'export function main() { return left + right - 42; }'),
        }
        for name, text in graph.items():
            (temporary / name).write_text(text + "\n")
        image = temporary / "diamond.zx"
        done = subprocess.run([COMPILER, "build", temporary / "entry.ts", "--target", "zx", "-o", image],
                              env=dict(env, ZIRAN_COMPILER_PROFILE="1"), capture_output=True,
                              text=True, check=True)
        records = report(done.stderr)["records"]
        for phase in ("frontend.check", "frontend.lower"):
            visits = [(Path(r["module"]).name, r["calls"]) for r in records
                      if r["phase"] == phase and Path(r["module"]).parent == temporary.resolve()]
            assert sorted(visits) == sorted((name, 1) for name in graph), (phase, visits)
            assert visits[0][0] == "leaf.ts" and visits[-1][0] == "entry.ts", (phase, visits)
        subprocess.run([COMPILER, "run", image], env=env, capture_output=True, check=True)

        # Fatal diagnostics cannot leave dangling references into unwound stacks.
        invalid = temporary / "bad.ts"
        invalid.write_text("export function main( {\n")
        failed = subprocess.run([str(COMPILER), "build", str(invalid), "-o", str(temporary / "bad.zx")],
                                env=dict(env, ZIRAN_COMPILER_PROFILE="1"), capture_output=True, text=True)
        assert failed.returncode != 0 and not (temporary / "bad.zx").exists()
        assert report(failed.stderr)["incomplete"]

        check_records(temporary, env)
    print("compiler profiling: 7 unchanged images, nested phases, diagnostics and longjmp passed")


if __name__ == "__main__":
    main()
