#!/usr/bin/env python3
"""Run after building tools/native-registers.c; use the compiler's normal build/."""
import argparse
import re
import subprocess
import time
from pathlib import Path


def main():
    compiler = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emitter", type=Path, default=compiler / "build/native-registers")
    parser.add_argument("--android-toolchain", type=Path,
                        help="NDK toolchains/llvm/prebuilt/linux-x86_64/bin for both Android ABI gates")
    args = parser.parse_args()
    output = args.emitter.resolve().parent
    ir = output / "native-regions.ll"
    executable = output / "native-regions"
    arm = output / "native-regions-arm.o"
    library = output / "native-regions.so"
    try:
        with ir.open("wb") as stream:
            subprocess.run([str(args.emitter), "--region-fixture"], stdout=stream, check=True)
        text = ir.read_text()
        regions = re.findall(r"define internal i64 @zx_region_.*?\n}", text, re.S)
        assert len(regions) > 1
        assert all(region.count("@zx_region_") == 1 for region in regions)
        # The caller owns scratch. Shared call helpers may allocate their own frames.
        assert all(" = alloca " not in region for region in regions)
        caller = re.search(r"define i32 @fn_zx_9\(.*?\n}", text, re.S)
        assert caller and "%borrow = alloca ptr" in caller.group()
        assert max(len(region.splitlines()) for region in regions) < 2304
        assert "optnone" not in text and "optsize" not in text
        print(f"regions={len(regions)} max_region_lines={max(len(r.splitlines()) for r in regions)}",
              flush=True)
        subprocess.run(["python3", str(compiler / "tools/native-ir-size.py"), str(ir)], check=True)
        for optimization in ("-O2", "-Os"):
            for lto in (False, True):
                command = ["clang-19", optimization]
                if lto:
                    command += ["-flto=thin", "-fuse-ld=lld"]
                start = time.monotonic()
                subprocess.run([*command, str(ir), str(compiler / "tools/native-regions-runtime.c"),
                                "-o", str(executable)], check=True)
                print(f"x86_64 {optimization} thin_lto={lto} compile_seconds={time.monotonic() - start:.3f}",
                      flush=True)
                subprocess.run([str(executable)], check=True)
        start = time.monotonic()
        subprocess.run(["clang-19", "-O2", "-target", "armv7a-linux-androideabi26",
                        "-c", str(ir), "-o", str(arm)], check=True)
        print(f"ARMv7 O2 ISel compile_seconds={time.monotonic() - start:.3f}", flush=True)
        if args.android_toolchain:
            for target in ("armv7a-linux-androideabi21", "aarch64-linux-android21"):
                cc = args.android_toolchain / (target + "-clang")
                start = time.monotonic()
                subprocess.run([str(cc), "-Os", "-flto=thin", "-gline-tables-only",
                                "-fPIC", "-ffunction-sections", "-fdata-sections", "-shared",
                                "-Wl,--no-undefined", "-Wl,--threads=1", str(ir),
                                str(compiler / "tools/native-regions-runtime.c"),
                                "-o", str(library)], check=True)
                print(f"{target} -Os ThinLTO link+ISel compile_seconds={time.monotonic() - start:.3f}",
                      flush=True)
    finally:
        for path in (ir, executable, arm, library):
            path.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
