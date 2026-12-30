#!/usr/bin/env python3
"""Check `ziran build --gpu`: the same images, a report of its stages, clear refusals.

    python3 src/compiler/tools/test_gpu_build.py --compiler PATH/ziran-compile
    python3 src/compiler/tools/test_gpu_build.py --compiler PATH/ziran-compile --large

The compiler must be one that can load libraries, so not one that FTLC built. ZIRAN_GPU
names the device. --large adds Ziran's own compiler, 67 C files.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCES = ["tests/benchmarks/gpu/hello.c", "examples/python-libs/main.c",
           *(f"examples/greetings/main.{kind}" for kind in ("ts", "js", "lua", "py", "c"))]


def large():
    sys.path.insert(0, str(ROOT / "tests/benchmarks/gpu"))
    import stages
    return stages.PROGRAMS["large"]()


class Builds:
    def __init__(self, compiler, folder):
        self.compiler, self.folder = compiler, folder
        self.env = {key: value for key, value in os.environ.items() if key != "ZIRAN_COMPILER_PROFILE"}
        self.env["ZIRAN_ROOT"] = str(ROOT)

    def run(self, *arguments, **settings):
        return subprocess.run([str(self.compiler), *map(str, arguments)], cwd=ROOT, capture_output=True,
                              text=True, env=dict(self.env, **settings))

    def image(self, name, arguments, *options):
        output = self.folder / name
        done = self.run("build", *arguments, "--target", "zx", "-o", output, *options)
        if done.returncode:
            sys.exit(f"{' '.join(arguments)[:200]} {' '.join(options)}\n{done.stderr}")
        return output.read_bytes(), done.stderr

    def refuse(self, words, *arguments, **settings):
        done = self.run(*arguments, **settings)
        reason = done.stderr.strip()
        if not done.returncode or words not in reason:
            sys.exit(f"{arguments}: expected a refusal with {words!r}, got {done.returncode}: {reason}")
        print(f"refused: {reason}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile")
    parser.add_argument("--large", action="store_true")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="gpu-build-") as temporary:
        folder = Path(temporary)
        builds = Builds(options.compiler.absolute(), folder)
        programs = [[source] for source in SOURCES]
        for index, arguments in enumerate(programs + ([large()] if options.large else [])):
            plain, quiet = builds.image("plain.zx", arguments)
            with_gpu, report = builds.image("gpu.zx", arguments, "--gpu")
            assert "gpu:" not in quiet, quiet
            assert report.startswith("gpu: ") or "\ngpu: " in report, report
            if plain != with_gpu:
                sys.exit(f"{arguments[0]}: --gpu changes the image")
            print(f"{arguments[0]}: {len(plain)} bytes, the same with --gpu")
            if not index:
                print(report.rstrip())

        # A folder builds every entry with the same option.
        project = folder / "project"
        project.mkdir()
        (project / "ziran.toml").write_text('[package]\nname = "gpu-check"\nversion = "0.1.0"\n\n'
                                            '[entries]\nfirst = "first.c"\nsecond = "second.c"\n')
        for name in ("first", "second"):
            (project / f"{name}.c").write_text("int main(void) { return 0; }\n")
        done = builds.run("build", project, "--gpu")
        assert not done.returncode, done.stderr
        assert (project / "build/first.zx").is_file() and (project / "build/second.zx").is_file()
        reported = sum(line.startswith("gpu: ") and "ms on" not in line and "no stage" not in line
                       and "into tokens" not in line for line in done.stderr.splitlines())
        assert reported == 2, done.stderr
        print("a project folder passes --gpu to both of its entries")

        source, output = SOURCES[0], folder / "refused.zx"
        builds.refuse("no such device", "build", source, "-o", output, "--gpu", ZIRAN_GPU="no such device")
        builds.refuse("--gpu cannot be used", "build", source, "-o", output, "--gpu",
                      VK_DRIVER_FILES=str(folder / "missing.json"))
        builds.refuse("--gpu requires", "check", source, "--gpu")
        builds.refuse("--gpu requires", "build", source, "--target", "web", "-o", folder / "site", "--gpu")
        assert not output.exists(), "a refused build wrote its output"


if __name__ == "__main__":
    main()
