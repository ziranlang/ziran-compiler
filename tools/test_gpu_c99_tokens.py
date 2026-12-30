#!/usr/bin/env python3
"""Compare the C tokens of gpu/c99_tokens.c with those of frontends/c99/lexer.c.

    python3 src/compiler/tools/test_gpu_c99_tokens.py                    # the GPU of this computer
    python3 src/compiler/tools/test_gpu_c99_tokens.py --device llvmpipe  # Mesa's software device
    python3 src/compiler/tools/test_gpu_c99_tokens.py --images           # whole .zx images too
    python3 src/compiler/tools/test_gpu_c99_tokens.py --sanitize         # memory errors and leaks
    python3 src/compiler/tools/test_gpu_c99_tokens.py --time             # times of both readers

It reads every C file and header of the Ziran checkout and its modules, hand-made edge
cases and random text, and compares each field of each token, each pair of brackets and
each error message. --images builds programs with and without --gpu, with every C file on
the GPU, and compares the bytes. That needs a ziran-compile that can load Vulkan, so not
one that FTLC built. --compiler names it; build/ziran-compile is the usual one.
"""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

COMPILER = Path(__file__).resolve().parents[1]
ROOT = COMPILER.parents[1]
# Not FTLC, whose programs cannot load a library such as Vulkan's.
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=gnu11", "-O2", "-Wall", "-DZIRAN_NATIVE", f"-I{ROOT / 'src'}"]
OWN = ["gpu/tests/c99_tokens.c", "gpu/c99_tokens.c"]
SHARED = ["gpu/device.c", "gpu/primitives.c", "frontends/c99/lexer.c", "core/arena.c",
          "core/diagnostics.c"]
IMAGES = ["examples/hello-world/main.c", "examples/python-libs/main.c", "examples/react/main.tsx"]
PARTS = 3
SANITIZE = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
            "-fno-omit-frame-pointer"]
# Mesa's AMD driver forgets 256 bytes each time it is unloaded, in the only call of
# pthread_once. The library is gone by the time of the report, so it has no name there.
DRIVER_LEAK = "leak:pthread_once\n"


def build(program, flags):
    objects = []
    for sources, strict in ((OWN, ["-Wextra", "-Werror"]), (SHARED, [])):
        for source in sources:
            objects.append(f"{program}-{source.replace('/', '-')}.o")
            subprocess.run([*CC, *FLAGS, *flags, *strict, "-c", str(COMPILER / source), "-o", objects[-1]],
                           check=True)
    subprocess.run([*CC, *flags, "-Wl,--wrap=exit", *objects, "-lm", "-o", program], check=True)


def c_files():
    """Name the C files of the checkout and of every module below it."""
    found, waiting = [], [ROOT]
    while waiting:
        folder = waiting.pop()
        listing = subprocess.run(["git", "-C", str(folder), "ls-files", "-s", "-z"], check=True,
                                 capture_output=True, text=True).stdout
        for entry in filter(None, listing.split("\0")):
            mode, name = entry.split(" ", 1)[0], entry.split("\t", 1)[1]
            path = folder / name
            if mode == "160000":
                if (path / ".git").exists():
                    waiting.append(path)
            elif path.suffix in (".c", ".h") and path.is_file():
                found.append(str(path.relative_to(ROOT)))
    return sorted(found)


def sanitizer_settings(folder):
    """Reports go to files, because the test catches what lexer.c writes as errors."""
    Path(f"{folder}/driver-leak").write_text(DRIVER_LEAK)
    return {"ASAN_OPTIONS": f"detect_leaks=1:fast_unwind_on_malloc=0:log_path={folder}/report",
            "LSAN_OPTIONS": f"suppressions={folder}/driver-leak:print_suppressions=0",
            "UBSAN_OPTIONS": f"print_stacktrace=1:log_path={folder}/report"}


def finish(process, name):
    output, _ = process.communicate()
    print(f"{name}: {output.strip()}")
    return process.returncode == 0


def compare_images(folder, device, compiler):
    env = dict(os.environ, ZIRAN_ROOT=str(ROOT), XDG_CACHE_HOME=f"{folder}/cache",
               ZIRAN_GPU_C99_BYTES="0")
    if device:
        env["ZIRAN_GPU"] = device
    good = True
    for number, source in enumerate(IMAGES):
        images = []
        for option in ([], ["--gpu"]):
            image = Path(folder) / f"{number}{'-gpu' if option else ''}.zx"
            result = subprocess.run([str(compiler), "build", str(ROOT / source), "--target", "zx",
                                     "-o", str(image), *option], env=env, capture_output=True, text=True)
            if result.returncode:
                sys.exit(f"{source} {' '.join(option)}\n{result.stderr.rstrip()}")
            images.append(image.read_bytes())
        report = [line for line in result.stderr.splitlines() if "C files" in line]
        same = images[0] == images[1]
        good = good and same and bool(report)
        print(f"{source}: {len(images[0])} bytes, {'the same' if same else 'DIFFERENT'} with --gpu; "
              f"{report[0] if report else 'the GPU read no C'}")
    return good


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--device", help="a part of the GPU's name")
    parser.add_argument("--images", action="store_true", help="also compare whole images")
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/ziran-compile", help="for --images")
    parser.add_argument("--sanitize", action="store_true", help="also find memory errors and leaks")
    parser.add_argument("--time", action="store_true", help="only measure batches of real files")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="gpu-c99-", dir=os.environ.get("TMPDIR")) as folder:
        program, listing = f"{folder}/tokens", f"{folder}/files.txt"
        build(program, SANITIZE if options.sanitize else [])
        env = dict(os.environ, **(sanitizer_settings(folder) if options.sanitize else {}))
        Path(listing).write_text("".join(f"{name}\n" for name in c_files()))
        command = [program, "--list", listing, "--root", str(ROOT)]
        if options.device:
            command += ["--device", options.device]
        if options.time:
            sys.exit(subprocess.run([*command, "--rounds", "9"], env=env).returncode)
        runs = {f"files, part {part + 1} of {PARTS}": ["--part", str(part), "--parts", str(PARTS)]
                for part in range(PARTS)}
        # Tiny chunks put an edge at every place of a token.
        runs |= {f"chunks of {size} bytes": ["--list", os.devnull, "--chunk", size, "--seed", size]
                 for size in ("4", "8", "128")}
        started = [(name, subprocess.Popen([*command, *extra], stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, text=True, env=env))
                   for name, extra in runs.items()]
        good = all([finish(process, name) for name, process in started])
        for report in sorted(Path(folder).glob("report.*")):
            good = False
            print(report.read_text())
        if good and options.images:
            good = compare_images(folder, options.device, options.compiler.resolve())
        sys.exit(0 if good else 1)


if __name__ == "__main__":
    main()
