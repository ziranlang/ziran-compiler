#!/usr/bin/env python3
"""Check profiling's nesting, failed scopes, quiet path and image equivalence."""

import json
import os
from pathlib import Path
import subprocess
import tempfile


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
            assert {"source", "setup", "discovery", "types", "link", "encode", "publish"} <= phases
            if case.startswith("react/"):
                assert {"c99.lex", "c99.preprocess", "c99.parse", "c99.prepare", "c99.lower"} <= phases
                counter = next(r for r in result["records"] if r["phase"] == "c99.modules.parsed")
                assert counter["count"] > 10
            subprocess.run([str(COMPILER), "inspect", str(measured)], env=env,
                           capture_output=True, check=True)

        # Fatal diagnostics cannot leave dangling references into unwound stacks.
        invalid = temporary / "bad.ts"
        invalid.write_text("export function main( {\n")
        failed = subprocess.run([str(COMPILER), "build", str(invalid), "-o", str(temporary / "bad.zx")],
                                env=dict(env, ZIRAN_COMPILER_PROFILE="1"), capture_output=True, text=True)
        assert failed.returncode != 0 and not (temporary / "bad.zx").exists()
        assert report(failed.stderr)["incomplete"]

        # Simulate a recoverable diagnostic longjmp, then leave its still-live
        # ancestor. The report marks the abandoned child rather than using it.
        fixture = temporary / "unwind.c"
        fixture.write_text(r'''
#include "profile.h"
#include <setjmp.h>
int main(void) {
  jmp_buf jump;
  CompilerProfile outer, child;
  compiler_profile_enter(&outer, "outer", "quoted\"\npath");
  if (!setjmp(jump)) {
    compiler_profile_enter(&child, "child", "");
    longjmp(jump, 1);
  }
  compiler_profile_leave(&outer);
  compiler_profile_count("items", 7);
  return 0;
}
''')
        executable = temporary / "unwind"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-I", str(ROOT / "src/compiler/core"), str(fixture),
                        str(ROOT / "src/compiler/core/profile.c"), "-o", str(executable)], check=True)
        done = subprocess.run([str(executable)], env=dict(env, ZIRAN_COMPILER_PROFILE="1"),
                              capture_output=True, text=True, check=True)
        result = report(done.stderr)
        assert result["incomplete"] and result["abandoned_scopes"] == 1
        assert next(r for r in result["records"] if r["phase"] == "outer")["module"] == 'quoted"\npath'
        assert next(r for r in result["records"] if r["phase"] == "items")["count"] == 7
    print("compiler profiling: 7 unchanged images, nested phases, diagnostics and longjmp passed")


if __name__ == "__main__":
    main()
