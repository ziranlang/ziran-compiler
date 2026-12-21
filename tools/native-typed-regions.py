#!/usr/bin/env python3
"""Compile a draft emitter from stdin without editing frozen generator sources."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import time


def run(command, **kwargs):
    start = time.monotonic()
    subprocess.run(command, check=True, **kwargs)
    print(json.dumps({"command": [str(arg) for arg in command],
                      "seconds": round(time.monotonic() - start, 6)}), flush=True)


def main():
    compiler = Path(__file__).resolve().parents[1]
    sdk = compiler.parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--patch", type=Path)
    parser.add_argument("--control", action="store_true", help="measure the unchanged shared emitter")
    parser.add_argument("--dense64", action="store_true", help="probe dense 64-argument typed calls")
    parser.add_argument("--managed", action="store_true", help="execute the managed CFG fixture")
    parser.add_argument("--scalar", action="store_true", help="execute scalar leaves and their guarded managed path")
    parser.add_argument("--structure-only", action="store_true", help="inspect generated IR without native compilation")
    parser.add_argument("--armv7-only", action="store_true", help="measure one actual optimized Android ABI")
    parser.add_argument("--line-budget", type=int, choices=(768, 2048, 4096),
                        help="in-memory emission-budget experiment; no shared-source edit")
    parser.add_argument("--map-bits", type=int, choices=(8, 16, 32),
                        help="force unsigned-map load emission for a focused backend check")
    parser.add_argument("--count", type=int, choices=(1025, 2305, 10005, 100005), default=2305)
    parser.add_argument("--android-toolchain", type=Path, required=True)
    args = parser.parse_args()
    if args.patch and args.control:
        parser.error("control uses the unchanged emitter; omit --patch")
    source = compiler / "codegen/native/llvm.c"
    original = source.read_bytes()
    emitter = (subprocess.check_output(["patch", "--quiet", "--output=-", str(source),
                                       str(args.patch)]) if args.patch else original)
    budget = re.search(rb"NATIVE_REGION_LINES = ([0-9]+)", emitter)
    if args.control:
        if args.line_budget is not None:
            parser.error("control uses its unchanged source budget")
    else:
        if not budget:
            parser.error("bounded emitter budget is missing")
        source_budget = int(budget[1])
        if args.line_budget is not None:
            if not args.patch:
                parser.error("budget experiments require --patch")
            emitter = emitter[:budget.start(1)] + str(args.line_budget).encode() + emitter[budget.end(1):]
        else:
            args.line_budget = source_budget
    if args.map_bits:
        assert args.patch and not args.control
        emitter, count = re.subn(rb"return count <= 256 \? 8 : count <= 65536 \? 16 : 32;",
                                 ("return count ? " + str(args.map_bits) + " : " + str(args.map_bits) + ";").encode(),
                                 emitter)
        assert count == 1
    assert b"open_memstream(" not in emitter
    fixture_name = ("native-registers.c" if args.managed else
                    "native-scalar-regions.c" if args.scalar else "native-typed-regions.c")
    runtime = compiler / "tools" / ("native-regions-runtime.c" if args.managed else
                                     "native-scalar-regions-runtime.c" if args.scalar else
                                     "native-typed-regions-runtime.c")
    fixture = (compiler / "tools" / fixture_name).read_bytes()
    fixture = fixture.replace(b'#include "../codegen/native/llvm.c"', emitter, 1)
    cache_home = os.environ.get("XDG_CACHE_HOME")
    home = Path(cache_home) if cache_home else Path.home() / ".cache"
    if not home.is_absolute():
        parser.error("XDG_CACHE_HOME must be an absolute path")
    cache = home / "ziran/projects" / hashlib.sha256(os.fsencode(sdk)).hexdigest() / "tests"
    cache.mkdir(parents=True, exist_ok=True)
    paths = []

    def temporary(suffix):
        with tempfile.NamedTemporaryFile(dir=cache, prefix="native-typed-", suffix=suffix) as file:
            path = Path(file.name)
        paths.append(path)
        return path

    try:
        executable, ir, host, library = [temporary(suffix) for suffix in ("-emitter", ".ll", "-host", ".so")]
        emitter_defines = (["-DNATIVE_REGION_DRAFT"] if not args.control else [])
        if args.map_bits:
            emitter_defines.append("-DNATIVE_MAP_FORCED")
        run(["clang-19", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-DZIRAN_NATIVE", *emitter_defines,
             "-I" + str(sdk / "src"), "-I" + str(compiler / "codegen/native"),
             "-ffunction-sections", "-fdata-sections", "-x", "c", "-", "-Wl,--gc-sections",
             "-lm", "-o", str(executable)], input=fixture)
        if args.managed:
            run([str(executable)])
        with ir.open("wb") as stream:
            options = (["--region-fixture"] if args.managed else
                       [str(args.count), *(["dense64"] if args.dense64 else [])])
            run([str(executable), *options], stdout=stream)
        report = runpy.run_path(str(compiler / "tools/native-ir-size.py"))["inspect"](ir)
        print(json.dumps(report), flush=True)
        if args.control:
            assert report["maximum_function"]["lines"] > 4000, report
        else:
            assert report["maximum_function"]["lines"] < args.line_budget + 232, report
            assert report["maximum_block"]["lines"] < args.line_budget + 232, report
        text = ir.read_text()
        roots = {}
        for name in ("zx_t0", "fn_zx_9", "scalar_zx_0", "zx_region_0_leaf_native"):
            match = re.search(r"^define [^\n]*@" + name + r"\(.*?^}", text, re.M | re.S)
            if match:
                roots[name] = len(match.group().splitlines())
        print(json.dumps({"line_budget": args.line_budget, "root_lines": roots}), flush=True)
        if not args.control:
            assert re.search(r"@zx_region_\d+_(?:typed_|leaf_region_)?map = private constant", text)
        if not args.control and not args.managed and not args.scalar:
            assert "@zx_region_0_typed_" in text and "@zx_region_1_typed_" in text
        assert "optnone" not in text
        if not args.control:
            assert "switch i32 %region" not in text
        if not args.managed and not args.scalar:
            assert "@zx_t1(i32 %depth1" in text  # Direct recursive typed calls remain native.
            assert "@fn_zx_" not in text
            assert "define internal i64 @zx_t5(" in text
            if not args.control:
                assert "@zx_region_0_typed_table = private constant" in text
            if args.dense64 and not args.control:
                assert "@zx_region_9_typed_" in text
        if args.structure_only:
            assert source.read_bytes() == original
            print("PASS structural emission; no backend/execution claim")
            return
        defines = ["-DTYPED_DENSE64"] if args.dense64 else []
        if args.scalar:
            defines.append("-DSCALAR_COUNT=" + str(args.count))
        for optimization in (() if args.armv7_only else ("-O2", "-Os")):
            for lto in (False, True):
                flags = ["-flto=thin", "-fuse-ld=lld"] if lto else []
                run(["clang-19", optimization, *flags, *defines, str(ir),
                     str(runtime), "-lm", "-o", str(host)])
                run([str(host)])
        for target in ("armv7a-linux-androideabi21", "aarch64-linux-android21"):
            if args.armv7_only and target.startswith("aarch64"):
                continue
            cc = args.android_toolchain / (target + "-clang")
            run([str(cc), *defines, "-Os", "-flto=thin", "-gline-tables-only", "-fPIC",
                 "-ffunction-sections", "-fdata-sections", "-shared", "-Wl,--no-undefined",
                 "-Wl,--threads=1", str(ir), str(runtime),
                 "-lm", "-o", str(library)])
            print(json.dumps({"target": target, "library_bytes": library.stat().st_size}), flush=True)
        assert source.read_bytes() == original, "shared generator changed during check"
        print("PASS native generator checks; shared source unchanged sha256=" + hashlib.sha256(original).hexdigest())
    finally:
        for path in paths:
            path.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
