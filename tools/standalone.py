#!/usr/bin/env python3
"""Build the compiler against the exact SDK sources in sdk.lock.json."""

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tarfile
import tempfile
import types


ROOT = Path(__file__).resolve().parent.parent
CORE = """value native protect frontend number load resources
verified apps async fiber context pattern""".split()
HOST = """platform/files platform/streams platform/posix/environment
platform/posix/files platform/posix/process""".split()
ELF = "ziran_elf ziran_elf_link ziran_elf_read".split()
HTML = "attributes reflection document storage tokenizer references".split()
# Independently packaged frontends, linked as archives built from these sources.
FRONTENDS = ("c99", "java", "lua", "python", "typescript")
# FTLC builds the check programs only when asked: FTLC=1, or ZIRAN_FTLC=1.
FTLC_OFF = ("", "0", "no", "off", "false")
CPUINFO = Path("/proc/cpuinfo")


def run(*args, **kwargs):
    return subprocess.run(*args, check=True, **kwargs)


def ftlc_unsupported():
    """Why FTLC cannot build here, or None. Its x64-linux release needs AVX2 and BMI2."""
    if (platform.system(), platform.machine()) != ("Linux", "x86_64"):
        return "FTLC runs only on x86-64 Linux"
    try:
        lines = CPUINFO.read_text().splitlines()
    except OSError:
        lines = []
    flags = next((line.partition(":")[2].split() for line in lines
                  if line.startswith("flags")), [])
    missing = [flag.upper() for flag in ("avx2", "bmi2") if flag not in flags]
    if missing:
        return f"this CPU has no {' and '.join(missing)}, which FTLC needs"
    if not shutil.which("ftlc"):
        return "no ftlc on PATH"
    return None


def machine_ftlc():
    """Read the SDK's per-machine switch without executing makefile code."""
    settings = Path.home() / ".config/ziran/build.mk"
    try:
        lines = settings.read_text().splitlines()
    except FileNotFoundError:
        return ""
    for line in lines:
        match = re.fullmatch(r"\s*ZIRAN_FTLC\s*\??=\s*(\w+)\s*(?:#.*)?", line)
        if match:
            return match[1]
    return ""


def check_cc():
    """Choose the compiler for the self-contained checks without downloading tools."""
    cc = os.environ.get("CC", "cc")
    # As in the SDK, explicit FTLC wins over CC, which wins over ZIRAN_FTLC.
    default = ""
    if "CC" not in os.environ and "FTLC" not in os.environ:
        default = os.environ.get("ZIRAN_FTLC")
        if default is None:
            default = machine_ftlc()
    if os.environ.get("FTLC", default).strip() in FTLC_OFF:
        return [cc]
    reason = ftlc_unsupported()
    if reason:
        raise SystemExit(f"ftlc: {reason}. Build with FTLC=0 to use {cc}.")
    return ["ftlc", "-j", "1"]


def build_check_tools(stage, spec_stage, output, flags):
    cc = check_cc()
    registers = output / "native-registers"
    run([*cc, *flags, "-ffunction-sections", "-fdata-sections",
         "src/compiler/tools/native-registers.c", "-Wl,--gc-sections",
         "-lm", "-o", str(registers)], cwd=stage)
    run([str(registers)], cwd=stage)
    validator = output / "zx01-check"
    run([*cc, "-std=c99", "-pedantic-errors", "-O2", "-Wall", "-Wextra",
         "-Werror", "-Isrc", "tests/wire-framing.c", "-o", str(validator)], cwd=spec_stage)
    return validator


def archive(repo, revision, output, paths=()):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile() as stream:
        run(["git", "-C", str(repo), "archive", revision, *paths], stdout=stream)
        stream.seek(0)
        with tarfile.open(fileobj=stream) as source:
            source.extractall(output, filter="data")


def load_tools(compiler):
    filename = compiler / "tools/frontend_package.py"
    tools = types.ModuleType("frontend_package")
    tools.__file__ = str(filename)
    exec(compile(filename.read_bytes(), str(filename), "exec"), tools.__dict__)
    return tools


@contextmanager
def staged_sources(sdk, runtime=None, spec=None, committed=False):
    """Export this compiler and its exact dependencies without changing checkouts.

    ``committed`` is False for working files, True for HEAD, or a revision."""
    sdk = Path(sdk).resolve(strict=True)
    selected = committed if isinstance(committed, str) else "HEAD"
    compiler_revision = subprocess.check_output(
        ["git", "-C", str(ROOT), "rev-parse", "--verify", selected + "^{commit}"],
        text=True).strip()
    lock = json.loads(subprocess.check_output(
        ["git", "-C", str(ROOT), "show", compiler_revision + ":sdk.lock.json"],
        text=True) if committed else (ROOT / "sdk.lock.json").read_text())
    origin = subprocess.check_output(
        ["git", "-C", str(sdk), "remote", "get-url", "origin"], text=True).strip()
    if origin != lock["repository"]:
        raise ValueError("SDK origin differs from sdk.lock.json")
    cache = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache")))
    cache = cache / "ziran-compiler"
    cache.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sources-", dir=cache) as temporary:
        stage = Path(temporary)
        archive(sdk, lock["revision"], stage,
                ("src", "tools/compiler-cache.py", "types", "LICENSE", "VERSION"))
        # The SDK's compiler is never a build input. Replace it with this repo.
        compiler = stage / "src/compiler"
        shutil.rmtree(compiler)
        if committed:
            archive(ROOT, compiler_revision, compiler)
        else:
            shutil.copytree(ROOT, compiler, ignore=shutil.ignore_patterns(
                ".git", "build", "__pycache__"))
        for name, revision in lock["modules"].items():
            archive(sdk / "modules" / name, revision, stage / "modules" / name)
        runtime = (runtime or sdk / "zx-runtime").resolve(strict=True)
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
        spec = (spec or sdk / "spec/zx-spec").resolve(strict=True)
        spec_origin = subprocess.check_output(
            ["git", "-C", str(spec), "remote", "get-url", "origin"], text=True).strip()
        if spec_origin != lock["spec"]["repository"]:
            raise ValueError("spec origin differs from sdk.lock.json")
        spec_stage = stage / "specification"
        archive(spec, lock["spec"]["revision"], spec_stage)
        spec_headers = spec_stage / "src"
        required_headers = {"builtin_ids.h", "capabilities.h", "descriptors.h",
                            "intrinsics01.h", "signatures.h", "ssa.h", "wire.h"}
        missing = sorted(name for name in required_headers
                         if not (spec_headers / name).is_file())
        if missing:
            raise ValueError("pinned specification is missing required headers: " +
                             ", ".join(missing))
        for header in spec_headers.glob("*.h"):
            destination = stage / "src/zx" / header.name
            if destination.is_symlink():
                destination.unlink()
            shutil.copyfile(header, destination)
        yield stage, compiler, spec_stage, lock, compiler_revision, cache


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--runtime", type=Path, help="pinned zx-runtime checkout; default SDK/zx-runtime")
    parser.add_argument("--spec", type=Path, help="pinned zx-spec checkout; default SDK/spec/zx-spec")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build",
                        help="final outputs and receipts; default: this compiler's build/")
    parser.add_argument("--committed", action="store_true",
                        help="build committed compiler sources; preserve local edits")
    parser.add_argument("--revision",
                        help="build this compiler commit instead of HEAD; implies --committed")
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    if not (sdk / "src/zx/wire.h").is_file() or args.jobs < 1:
        parser.error("--sdk must name the SDK checkout; --jobs must be positive")
    output = args.build_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if args.revision:
        args.committed = args.revision
    with staged_sources(sdk, args.runtime, args.spec, args.committed) as snapshot:
        stage, compiler, spec_stage, lock, compiler_revision, cache = snapshot
        sources = [f"src/compiler/{name}" for name in
                   (compiler / "tools/sources.list").read_text().split()]
        tools = load_tools(compiler)
        packages = {name: tools.load_package(name, compiler / "frontends")
                    for name in FRONTENDS}
        receipts = {}
        for name in tools.link_order(packages):
            package = packages[name]
            receipts[name] = tools.build_archive(package, stage, output, cache / name)
            for unit in package.UNITS:
                source = f"src/compiler/frontends/{name}/{unit}"
                if sources.count(source) != 1:
                    raise ValueError(f"source manifest must contain {source} exactly once")
                sources.remove(source)
        tools.check_boundaries(receipts)
        archives = [str(output / packages[name].ARCHIVE) for name in tools.link_order(packages)]
        core = [f"src/zx/{name}.c" for name in CORE] + ["src/pcre2.c"]
        sources += ["src/zx/execute.c", "modules/json/host.c", *core]
        sources += [f"modules/elf/{name}.c" for name in ELF]
        sources += [f"src/{name}.c" for name in HOST]
        sources += [f"src/ui/html/{name}.c" for name in HTML]
        cc = os.environ.get("CC", "cc")
        flags = [cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-DZIRAN_NATIVE", "-Isrc"]
        helper = stage / "cache-retain"
        run([cc, "-std=c99", "-O2", "-o", str(helper), "src/compiler/tools/cache-retain.c"], cwd=stage)
        executable = output / "ziran-compile"
        env = dict(os.environ, MAKEFLAGS=f"-j{args.jobs}")
        run([str(helper), "python3", "tools/compiler-cache.py", str(cache / "compiler"),
             str(executable), *flags, "--", *sources, "--link",
             *archives, "-lm"], cwd=stage, env=env)
        executable.chmod(0o755)
        result = {"sdk": lock, "compiler_committed": bool(args.committed),
                  "compiler_revision": compiler_revision,
                  "compiler_sources_sha256": {
                      str(path.relative_to(compiler)): hashlib.sha256(path.read_bytes()).hexdigest()
                      for path in sorted(compiler.rglob("*"))
                      if path.is_file() and "__pycache__" not in path.parts},
                  "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
                  "frontends": receipts, "frontend_boundaries_checked": True}
        if args.check:
            # Runtime-loaded Lua chunks use a bridge outside the main executable.
            run([*flags, "-fsyntax-only", "src/compiler/frontends/lua/compile.c"], cwd=stage)
            result["lua_compiler_unit_checked"] = True
            validator = build_check_tools(stage, spec_stage, output, flags[1:])
            result["native_registers_checked"] = True
            # Build an independent saved-image consumer from the same pinned SDK.
            runner = output / "zx-core"
            run([str(helper), "python3", "tools/compiler-cache.py", str(cache / "runner"),
                 str(runner), *[flag for flag in flags if flag != "-DZIRAN_NATIVE"], "--", "src/zx/main.c", "src/zx/launch.c",
                 "src/zx/execute.c", "modules/json/host.c", *core,
                 "src/platform/posix/host.c"],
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
            run([str(validator), str(image)])
            # Each frontend package checks its fixtures against its language oracle.
            result["frontend_interoperability"] = {
                name: tools.load_checks(package).verify(
                    executable, runner, validator, package.ROOT, output, env)
                for name, package in packages.items()}
            run(["python3", str(compiler / "tools/entry-constants.py"),
                 str(executable), str(runner)], cwd=stage, env=env)
            result["entry_constants_checked"] = True
            run(["python3", str(compiler / "tools/block-arguments.py"),
                 str(executable), str(runner)], cwd=stage, env=env)
            result["block_arguments_checked"] = True
            actual = subprocess.check_output([str(runner), str(image)], env=env, text=True)
            if actual != "compiler-extraction 42\n":
                raise AssertionError(repr(actual))
            damaged = stage / "malformed.zx"
            damaged.write_bytes(image.read_bytes()[:-1])
            rejected = subprocess.run([str(runner), str(damaged)], env=env,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            if not rejected.returncode:
                raise AssertionError("runner accepted truncated image")
            object_source = stage / "object-smoke.mjs"
            shutil.copyfile(compiler / "tools/object-smoke.mjs", object_source)
            object_image = output / "object-smoke.zx"
            run([str(executable), "encode", str(object_source), "-o", str(object_image)], env=env)
            run([str(validator), str(object_image)])
            object_output = subprocess.check_output([str(runner), str(object_image)], env=env, text=True)
            if object_output != "object-adapter 43\n":
                raise AssertionError(repr(object_output))
            result.update(object_image_sha256=hashlib.sha256(object_image.read_bytes()).hexdigest(),
                          object_saved_image_output=object_output.strip())
            alias_source = stage / "object-alias.ts"
            shutil.copyfile(compiler / "tools/object-alias.ts", alias_source)
            alias_image = output / "object-alias.zx"
            run([str(executable), "encode", str(alias_source), "-o", str(alias_image)], env=env)
            run([str(validator), str(alias_image)])
            alias_output = subprocess.check_output([str(runner), str(alias_image)], env=env, text=True)
            if alias_output != "object-alias 43\n":
                raise AssertionError(repr(alias_output))
            for receiver in ("Object", "ctor"):
                alias_source.write_text(f'const ctor = Object; const bad = {receiver}.noSuchStatic;\n')
                invalid = subprocess.run([str(executable), "check", str(alias_source)], env=env,
                                         capture_output=True, text=True)
                if not invalid.returncode or 'TS2339' not in invalid.stderr or 'noSuchStatic' not in invalid.stderr:
                    raise AssertionError((invalid.stdout, invalid.stderr))
            result.update(object_alias_output=alias_output.strip(), object_invalid_member_rejected=True)
            math_source = stage / "math-smoke.ts"
            math_source.write_text('import { print } from "ziran";\n'
                                   'const namespace = Math;\n'
                                   'export function main() {\n'
                                   '  if (namespace !== Math || !Object.is(Math.round(-0.5), -0) ||\n'
                                   '      !Number.isNaN(Math.pow(-1, Infinity)) ||\n'
                                   '      Math.sumPrecise([1e16, 1, -1e16]) !== 1) {\n'
                                   '    throw new Error("Math adapter boundary");\n'
                                   '  }\n'
                                   '  print("math-adapter", namespace.abs(-43));\n'
                                   '}\n')
            math_image = output / "math-smoke.zx"
            run([str(executable), "encode", str(math_source), "-o", str(math_image)], env=env)
            run([str(validator), str(math_image)])
            math_output = subprocess.check_output([str(runner), str(math_image)], env=env, text=True)
            if math_output != "math-adapter 43\n":
                raise AssertionError(repr(math_output))
            math_source.write_text('Math.abs("bad");\n')
            invalid_math = subprocess.run([str(executable), "check", str(math_source)], env=env,
                                          capture_output=True, text=True)
            if not invalid_math.returncode or 'TS2345' not in invalid_math.stderr:
                raise AssertionError((invalid_math.stdout, invalid_math.stderr))
            result.update(image_sha256=hashlib.sha256(image.read_bytes()).hexdigest(),
                          saved_image_output=actual.strip(), malformed_rejected=True,
                          math_image_sha256=hashlib.sha256(math_image.read_bytes()).hexdigest(),
                          math_saved_image_output=math_output.strip(), math_type_rejected=True)
        (output / "verification.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps({key: value for key, value in result.items()
                          if key != "compiler_sources_sha256"}, indent=2))


if __name__ == "__main__":
    main()
