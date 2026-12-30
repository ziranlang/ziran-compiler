#!/usr/bin/env python3
"""Check `ziran cc --gpu`: the same objects and programs, and clear refusals.

    python3 src/compiler/tools/test_gpu_machine.py --compiler PATH/ziran-compile

The compiler must be one that can load libraries, so not one that FTLC built. ZIRAN_GPU
names the device.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT.parents[1]
FILES = [*sorted((ROOT / "frontends/c99/tests/linux").glob("*.c")), *sorted((ROOT / "machine").glob("*.c")),
         *(ROOT / "frontends/c99" / name for name in ("lexer.c", "parser.c", "preproc.c"))]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--compiler", type=Path, default=SDK / "build/ziran-compile")
    compiler = parser.parse_args().compiler.absolute()
    # Rules that are older on the GPU would write other bytes.
    subprocess.run([sys.executable, ROOT / "tools/gpu-shaders.py", "--check", "machine_items",
                    "machine_shrink"], check=True)

    with tempfile.TemporaryDirectory(prefix="gpu-machine-") as temporary:
        folder = Path(temporary)

        def cc(*arguments, cwd=folder, **settings):
            return subprocess.run([compiler, "cc", *map(str, arguments)], cwd=cwd, capture_output=True,
                                  text=True, env=dict(os.environ, ZIRAN_ROOT=str(SDK), **settings))

        def objects(name, *options):
            output = folder / name
            output.mkdir()
            done = cc("-c", "-std=gnu11", "-DZIRAN_NATIVE", "-I" + str(SDK / "src"), *options, *FILES,
                      cwd=output)
            if done.returncode:
                sys.exit(f"{' '.join(options)}: {done.stderr}")
            assert ("gpu: " in done.stderr) == ("--gpu" in options), done.stderr
            return {path.name: path.read_bytes() for path in output.iterdir()}

        for level in ("-O0", "-O1", "-O2"):
            plain, with_gpu = objects("plain" + level, level), objects("gpu" + level, level, "--gpu")
            assert len(plain) == len(FILES), "two files have the same name"
            different = [name for name in plain if plain[name] != with_gpu[name]]
            if different:
                sys.exit(f"{level}: --gpu changes {', '.join(different)}")
            print(f"{level}: {len(plain)} objects, {sum(map(len, plain.values()))} bytes, the same with --gpu")

        (folder / "main.c").write_text("int main(void) { return 7; }\n")
        (folder / "empty.c").write_text("typedef int nothing;\n")
        done = cc("--gpu", "main.c", "empty.c", "-o", "program")
        assert not done.returncode, done.stderr
        assert subprocess.run([folder / "program"]).returncode == 7
        done = cc("--gpu", "-c", "empty.c")
        assert not done.returncode, done.stderr
        print("a program runs, and a file without functions compiles")

        for words, settings in (("no such device", {"ZIRAN_GPU": "no such device"}),
                                ("--gpu cannot be used", {"VK_DRIVER_FILES": str(folder / "missing.json")})):
            done = cc("--gpu", "main.c", "-o", "refused", **settings)
            if done.returncode != 1 or words not in done.stderr:
                sys.exit(f"expected a refusal with {words!r}, got {done.returncode}: {done.stderr}")
            print(f"refused: {done.stderr.strip()}")
        assert not (folder / "refused").exists(), "a refused build wrote its output"


if __name__ == "__main__":
    main()
