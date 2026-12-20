#!/usr/bin/env python3
"""Build the compiler against the exact SDK sources in sdk.lock.json."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parent
COMPILER = """main zx01 llvm native_profile native_io native_features process
run_image services natives build inspect packages package_update strings memory
lexer parser type_syntax jsx modules link bind types library type_operators check
check_types check_flow check_discriminant check_expression interface lower
type_records type_views member_lookup object_spread inspect_html html website
environment java/parser python/parser lua/lexer lua/parser lua/modules lua/lower
c99/lexer c99/preproc c99/parser c99/types c99/lower""".split()
CORE = """value native table lua protect frontend number load json resources
verified apps async fiber context""".split()
HOST = """platform/files platform/streams platform/posix/environment
platform/posix/files platform/posix/process""".split()
HTML = "attributes reflection document storage tokenizer references".split()


def run(*args, **kwargs):
    return subprocess.run(*args, check=True, **kwargs)


def archive(repo, revision, output, paths=()):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile() as stream:
        run(["git", "-C", str(repo), "archive", revision, *paths], stdout=stream)
        stream.seek(0)
        with tarfile.open(fileobj=stream) as source:
            source.extractall(output, filter="data")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--runtime", type=Path, help="pinned zx-runtime checkout; default SDK/zx-runtime")
    parser.add_argument("--spec", type=Path, help="pinned zx-spec checkout; default SDK/spec/zx-spec")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--committed", action="store_true",
                        help="build committed compiler sources; preserve local edits")
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    if not (sdk / "src/zx/wire.h").is_file() or args.jobs < 1:
        parser.error("--sdk must name the SDK checkout; --jobs must be positive")
    compiler_revision = subprocess.check_output(
        ["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
    lock = json.loads((ROOT / "sdk.lock.json").read_text())
    origin = subprocess.check_output(
        ["git", "-C", str(sdk), "remote", "get-url", "origin"], text=True).strip()
    if origin != lock["repository"]:
        raise ValueError("SDK origin differs from sdk.lock.json")
    cache = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache")))
    cache = cache / "ziran-compiler"
    cache.mkdir(parents=True, exist_ok=True)
    output = ROOT / "build"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sources-", dir=cache) as temporary:
        stage = Path(temporary)
        archive(sdk, lock["revision"], stage,
                ("src", "tools/compiler-cache.py", "tools/cache-retain.c", "types", "LICENSE", "VERSION"))
        # The SDK's compiler is never a build input. Replace it with this repo.
        compiler = stage / "src/compiler"
        shutil.rmtree(compiler)
        if args.committed:
            archive(ROOT, compiler_revision, compiler)
        else:
            shutil.copytree(ROOT, compiler, ignore=shutil.ignore_patterns(
                ".git", "build", "__pycache__"))
        for name, revision in lock["modules"].items():
            archive(sdk / "modules" / name, revision, stage / "modules" / name)
        runtime = (args.runtime or sdk / "zx-runtime").resolve(strict=True)
        runtime_origin = subprocess.check_output(
            ["git", "-C", str(runtime), "remote", "get-url", "origin"], text=True).strip()
        if runtime_origin != lock["runtime"]["repository"]:
            raise ValueError("runtime origin differs from sdk.lock.json")
        runtime_stage = stage / "runtime-package"
        archive(runtime, lock["runtime"]["revision"], runtime_stage, ("src",))
        for path in (runtime_stage / "src").rglob("*"):
            if path.is_file():
                destination = stage / path.relative_to(runtime_stage)
                destination.parent.mkdir(parents=True, exist_ok=True)
                if destination.is_symlink():
                    destination.unlink()
                shutil.copyfile(path, destination)
        spec = (args.spec or sdk / "spec/zx-spec").resolve(strict=True)
        spec_origin = subprocess.check_output(
            ["git", "-C", str(spec), "remote", "get-url", "origin"], text=True).strip()
        if spec_origin != lock["spec"]["repository"]:
            raise ValueError("spec origin differs from sdk.lock.json")
        spec_stage = stage / "specification"
        archive(spec, lock["spec"]["revision"], spec_stage)
        for header in (spec_stage / "src/zx").glob("*.h"):
            destination = stage / "src/zx" / header.name
            if destination.is_symlink():
                destination.unlink()
            shutil.copyfile(header, destination)
        sources = [f"src/compiler/{name}.c" for name in COMPILER]
        if (compiler / "arena.c").is_file():
            sources.append("src/compiler/arena.c")
        core = [f"src/zx/{name}.c" for name in CORE] + ["src/pcre2.c"]
        sources += ["src/zx/execute.c", *core]
        sources += [f"src/{name}.c" for name in HOST]
        sources += [f"src/ui/html/{name}.c" for name in HTML]
        cc = os.environ.get("CC", "cc")
        flags = [cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-DZIRAN_NATIVE", "-Isrc"]
        helper = stage / "cache-retain"
        run([cc, "-std=c99", "-O2", "-o", str(helper), "tools/cache-retain.c"], cwd=stage)
        executable = output / "ziran-compile"
        env = dict(os.environ, MAKEFLAGS=f"-j{args.jobs}")
        run([str(helper), "python3", "tools/compiler-cache.py", str(cache / "compiler"),
             str(executable), *flags, "--", *sources], cwd=stage, env=env)
        executable.chmod(0o755)
        result = {"sdk": lock, "compiler_committed": args.committed,
                  "compiler_revision": compiler_revision,
                  "compiler_sources_sha256": {
                      str(path.relative_to(compiler)): hashlib.sha256(path.read_bytes()).hexdigest()
                      for path in sorted(compiler.rglob("*")) if path.is_file()},
                  "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest()}
        if args.check:
            # Build an independent saved-image consumer from the same pinned SDK.
            runner = output / "zx-core"
            run([str(helper), "python3", "tools/compiler-cache.py", str(cache / "runner"),
                 str(runner), *[flag for flag in flags if flag != "-DZIRAN_NATIVE"], "--", "src/zx/main.c", "src/zx/launch.c",
                 "src/zx/execute.c", *core, "src/platform/posix/host.c"],
                cwd=stage, env=env)
            runner.chmod(0o755)
            source = stage / "smoke.ts"
            source.write_text('import { print } from "ziran";\n'
                              'export function main() { print("compiler-extraction", 6 * 7); }\n')
            image = output / "smoke.zx"
            env = dict(os.environ, ZIRAN_ROOT=str(stage))
            # BUILD_DIR belongs to the SDK checkout launcher, not this standalone tool.
            env.pop("BUILD_DIR", None)
            run([str(executable), "encode", str(source), "-o", str(image)], env=env)
            run([str(executable), "inspect", str(image), "--graph"], env=env,
                stdout=subprocess.DEVNULL)
            validator = output / "zx01-check"
            run([cc, "-std=c99", "-pedantic-errors", "-O2", "-Wall", "-Wextra",
                 "-Werror", "-Isrc", "tests/zx-image/wire-framing.c", "-o", str(validator)],
                cwd=spec_stage)
            run([str(validator), str(image)])
            actual = subprocess.check_output([str(runner), str(image)], env=env, text=True)
            if actual != "compiler-extraction 42\n":
                raise AssertionError(repr(actual))
            damaged = stage / "malformed.zx"
            damaged.write_bytes(image.read_bytes()[:-1])
            rejected = subprocess.run([str(runner), str(damaged)], env=env,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if not rejected.returncode:
                raise AssertionError("runner accepted truncated image")
            result.update(image_sha256=hashlib.sha256(image.read_bytes()).hexdigest(),
                          saved_image_output=actual.strip(), malformed_rejected=True)
        (output / "verification.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps({key: value for key, value in result.items()
                          if key != "compiler_sources_sha256"}, indent=2))


if __name__ == "__main__":
    main()
