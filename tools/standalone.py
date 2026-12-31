#!/usr/bin/env python3
"""Build the compiler against the exact SDK sources in sdk.lock.json."""

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import shlex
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
FRONTENDS = ("c99", "go", "java", "kotlin", "lua", "pascalscript", "python", "typescript")


def run(*args, **kwargs):
    return subprocess.run(*args, check=True, **kwargs)


def check_cc():
    """The compiler of the self-contained checks."""
    return shlex.split(os.environ.get("CC", "cc"))


def check_registers(stage, output, flags):
    cc = check_cc()
    registers = output / "native-registers"
    run([*cc, *flags, "-ffunction-sections", "-fdata-sections",
         "src/compiler/tools/native-registers.c", "-Wl,--gc-sections",
         "-lm", "-o", str(registers)], cwd=stage)
    run([str(registers)], cwd=stage)


def build_validator(spec_stage, output):
    cc = check_cc()
    validator = output / "zx01-check"
    run([*cc, "-std=c99", "-pedantic-errors", "-O2", "-Wall", "-Wextra",
         "-Werror", "-Isrc", "tests/wire-framing.c", "-o", str(validator)], cwd=spec_stage)
    return validator


def provider_manifests(languages):
    modules = ("lua", "time", "math", "json", "host", "process")
    return [f"modules/{name}/native.json" for name in modules
            if name != "lua" or name in languages]


def write_registry(stage, manifests):
    names = [json.loads((stage / path).read_text())["register"] for path in manifests]
    if any(not name.isascii() or not name.isidentifier() for name in names):
        raise ValueError("invalid native provider name")
    lines = ['#include "zx/runtime.h"']
    lines.extend(f"void {name}(ZxRuntime *, void *);" for name in names)
    lines.append("void zx_runner_register(ZxRuntime *r, void *platform) {")
    lines.extend(f"  {name}(r, platform);" for name in names)
    lines.append("}")
    (stage / "register.c").write_text("\n".join(lines) + "\n")


def build_runner(stage, output, cache, helper, flags, core, env, languages=FRONTENDS):
    """Use the SDK's POSIX loader and its direct-image provider contracts."""
    def build(name, options, sources, libraries):
        target = output / name
        run([str(helper), "python3", "tools/compiler-cache.py", str(cache / name),
             str(target), *flags, *options, "--", *sources, "--link", *libraries],
            cwd=stage, env=env)
        return target

    def provider_sources(*manifests):
        return subprocess.check_output(
            ["python3", "tools/runner/sources.py", "native", *manifests],
            cwd=stage, text=True).splitlines()

    runner = build("ziran-run", ["-DZIRAN_POSIX_RUNNER", "-DZX_DIRECT_CLIB",
                                  "-Imodules/host", "-pthread"],
                   ["modules/host/clib.c", "src/zx/main.c", "src/zx/launch.c",
                    "src/zx/execute.c", *core, "modules/json/host.c", "src/zx/runner.c",
                    "src/zx/hot_code.c", "src/zx/ui/timers.c", "modules/host/services.c",
                    "modules/host/c_service.c", "src/platform/posix/host.c"],
                   ["-Wl,--export-dynamic", "-lm", "-ldl", "-pthread"])
    runner.chmod(0o755)
    # The loader resolves these names beside the executable and checks their ABI.
    # The SDK desktop registry includes the Lua compiler unconditionally.
    # Generate the POSIX registry from exactly the manifests linked here.
    manifests = provider_manifests(languages)
    native = provider_sources(*manifests)
    write_registry(stage, manifests)
    build("zx-modules.so", ["-fPIC"],
          ["src/zx/provider_abi.c", "register.c", *native], ["-shared", "-lm"])
    build("zx-process.so", ["-fPIC", "-Imodules/host"],
          ["src/zx/provider_abi.c", "modules/json/host.c",
           *provider_sources("modules/process/service.json")], ["-shared", "-lm", "-ldl"])
    return runner


def archive(repo, revision, output, paths=(), *, prefix=""):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile() as stream:
        run(["git", "-C", str(repo), "archive", "--prefix=" + prefix, revision, *paths], stdout=stream)
        stream.seek(0)
        with tarfile.open(fileobj=stream) as source:
            source.extractall(output, filter="data")


def module_pins(revision):
    """Read exact module revisions, including trees from before extraction."""
    entries = subprocess.check_output(
        ["git", "-C", str(ROOT), "ls-tree", "-rz", revision, "--", "frontends", "shared"],
        text=True)
    pins = {}
    for entry in entries.split("\0"):
        if entry.startswith("160000 commit "):
            metadata, path = entry.split("\t", 1)
            pins[path] = metadata.split()[2]
    return pins


def frontend_pins(revision):
    return {path.removeprefix("frontends/"): pin for path, pin in module_pins(revision).items()
            if path.startswith("frontends/")}


def module_repo(path):
    repo = ROOT / path
    if not (repo / ".git").exists():
        raise ValueError(f"missing compiler module repository at {repo}")
    return repo


def committed_file(revision, path):
    """Read a compiler file at its recorded revision, even across a gitlink."""
    repo = ROOT
    path = Path(path).as_posix()
    if path.startswith(("frontends/", "shared/")):
        for mount, pin in module_pins(revision).items():
            if path.startswith(mount + "/"):
                repo, revision, path = module_repo(mount), pin, path[len(mount) + 1:]
                break
    return subprocess.check_output(["git", "-C", str(repo), "show", f"{revision}:{path}"])


def load_tools(compiler):
    filename = compiler / "tools/frontend_package.py"
    tools = types.ModuleType("frontend_package")
    tools.__file__ = str(filename)
    exec(compile(filename.read_bytes(), str(filename), "exec"), tools.__dict__)
    return tools


@contextmanager
def staged_sources(sdk, runtime=None, spec=None, committed=False, frontends=None, *, prepare_records=False):
    """Export this compiler and its exact dependencies without changing checkouts.

    ``committed`` is False for working files, True for HEAD, or a revision."""
    sdk = Path(sdk).resolve(strict=True)
    selected = committed if isinstance(committed, str) else "HEAD"
    compiler_revision = subprocess.check_output(
        ["git", "-C", str(ROOT), "rev-parse", "--verify", selected + "^{commit}"],
        text=True).strip()
    lock = json.loads(committed_file(compiler_revision, "sdk.lock.json") if committed
                      else (ROOT / "sdk.lock.json").read_bytes())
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
                ("src", "tools/compiler-cache.py", "tools/runner/sources.py",
                 "types", "LICENSE", "VERSION"))
        # git archive leaves submodule directories empty. Follow the locked SDK's
        # own gitlinks, never HEAD in the platform or UI checkout.
        mounts = subprocess.check_output(
            ["git", "-C", str(sdk), "ls-tree", lock["revision"], "--", "src/platform", "src/ui"],
            text=True)
        for entry in mounts.splitlines():
            mode, kind, pin, mount = entry.split()
            if mode == "160000" and kind == "commit":
                archive(sdk / mount, pin, stage, prefix=mount + "/")
        # The SDK's compiler is never a build input. Replace it with this repo.
        compiler = stage / "src/compiler"
        shutil.rmtree(compiler)
        pins = module_pins(compiler_revision) if committed else {}
        ignore = shutil.ignore_patterns(".git", "build", "__pycache__")
        if committed:
            archive(ROOT, compiler_revision, compiler)
        else:
            def exclude(path, names):
                return ignore(path, names) | ({"frontends", "shared"} if Path(path) == ROOT else set())
            shutil.copytree(ROOT, compiler, ignore=exclude)

        def export(mount):
            if committed:
                if mount in pins:
                    archive(module_repo(mount), pins[mount], compiler / mount)
            else:
                shutil.copytree(ROOT / mount, compiler / mount, ignore=ignore)

        seen = set()
        if frontends:
            tools = load_tools(compiler)
            pending = list(frontends)
            needs_jvm = False
            while pending:
                name = pending.pop()
                if name in seen:
                    continue
                if name not in FRONTENDS:
                    raise ValueError(f"unknown frontend dependency {name}")
                seen.add(name)
                export("frontends/" + name)
                package = tools.load_package(name)
                pending.extend(package.REQUIRES)
                if (prepare_records and "c99" not in frontends and
                        getattr(package, "RECORD_PROVIDERS", ())):
                    # SDK records come from C sources and the shared parents.ts probe.
                    pending.extend(("c99", "typescript"))
                needs_jvm |= package.USES_JVM
            if needs_jvm:
                export("shared/jvm")
        elif committed:
            for mount in pins:
                export(mount)
        else:
            for mount in ("frontends", "shared"):
                export(mount)
        optional = lock.get("frontend_modules", {})
        required_modules = {module for language in seen
                            for module in optional.get(language, ())}
        optional_modules = {module for modules in optional.values() for module in modules}
        for name, revision in lock["modules"].items():
            if frontends and name in optional_modules and name not in required_modules:
                continue
            archive(sdk / "modules" / name, revision, stage / "modules" / name)
        runtime = (runtime or sdk / "zx-runtime").resolve(strict=True)
        runtime_origin = subprocess.check_output(
            ["git", "-C", str(runtime), "remote", "get-url", "origin"], text=True).strip()
        if runtime_origin != lock["runtime"]["repository"]:
            raise ValueError("runtime origin differs from sdk.lock.json")
        archive(runtime, lock["runtime"]["revision"], stage / "zx-runtime", ("src",))
        runner = sdk / "zx-runner"
        runner_origin = subprocess.check_output(
            ["git", "-C", str(runner), "remote", "get-url", "origin"], text=True).strip()
        if runner_origin != lock["runner"]["repository"]:
            raise ValueError("runner origin differs from sdk.lock.json")
        archive(runner, lock["runner"]["revision"], stage / "zx-runner", ("src",))
        spec = (spec or sdk / "spec/zx-spec").resolve(strict=True)
        spec_origin = subprocess.check_output(
            ["git", "-C", str(spec), "remote", "get-url", "origin"], text=True).strip()
        if spec_origin != lock["spec"]["repository"]:
            raise ValueError("spec origin differs from sdk.lock.json")
        spec_stage = stage / "spec/zx-spec"
        archive(spec, lock["spec"]["revision"], spec_stage)
        spec_headers = spec_stage / "src"
        required_headers = {"builtin_ids.h", "capabilities.h", "descriptors.h",
                            "intrinsics01.h", "signatures.h", "ssa.h", "wire.h"}
        missing = sorted(name for name in required_headers
                         if not (spec_headers / name).is_file())
        if missing:
            raise ValueError("pinned specification is missing required headers: " +
                             ", ".join(missing))
        yield stage, compiler, spec_stage, lock, compiler_revision, cache


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--runtime", type=Path, help="pinned zx-runtime checkout; default SDK/zx-runtime")
    parser.add_argument("--spec", type=Path, help="pinned zx-spec checkout; default SDK/spec/zx-spec")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--frontend", action="append", choices=FRONTENDS, metavar="NAME",
                        help="build NAME and its dependencies and check NAME fixtures (repeatable)")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build",
                        help="final outputs and receipts; default: this compiler's build/")
    parser.add_argument("--committed", action="store_true",
                        help="build committed compiler sources; preserve local edits")
    parser.add_argument("--revision",
                        help="build this compiler commit instead of HEAD; implies --committed")
    args = parser.parse_args()
    if args.frontend and not args.check:
        parser.error("--frontend requires --check")
    sdk = args.sdk.resolve(strict=True)
    if not (sdk / "src/zx/wire.h").is_file() or args.jobs < 1:
        parser.error("--sdk must name the SDK checkout; --jobs must be positive")
    output = args.build_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if args.revision:
        args.committed = args.revision
    with staged_sources(sdk, args.runtime, args.spec, args.committed, args.frontend,
                        prepare_records=True) as snapshot:
        stage, compiler, spec_stage, lock, compiler_revision, cache = snapshot
        sources = [f"src/compiler/{name}" for name in
                   (compiler / "tools/sources.list").read_text().split()]
        tools = load_tools(compiler)
        languages = FRONTENDS
        if args.frontend:
            bootstrap = tools.load_module("bootstrap", compiler / "tools/bootstrap.py")
            languages = sorted(bootstrap.select(args.frontend, portable=False))
        packages = {name: tools.load_package(name, compiler / "frontends") for name in languages}
        build_packages = packages.copy()
        if "c99" not in packages and any(getattr(p, "RECORD_PROVIDERS", ()) for p in packages.values()):
            for name in ("c99", "typescript"):
                if name not in packages:
                    build_packages[name] = tools.load_package(name, compiler / "frontends")
        receipts = {}
        for name in tools.link_order(build_packages):
            package = build_packages[name]
            receipts[name] = tools.build_archive(package, stage, output, cache / name)
            for unit in package.UNITS:
                source = f"src/compiler/frontends/{name}/{unit}"
                if sources.count(source) != 1:
                    raise ValueError(f"source manifest must contain {source} exactly once")
                sources.remove(source)
        tools.check_boundaries(receipts)
        core = [f"src/zx/{name}.c" for name in CORE] + ["src/pcre2.c"]
        sources += ["src/zx/execute.c", "modules/json/host.c", *core]
        sources += ["modules/asm/ziran_asm.c"]
        sources += [f"modules/elf/{name}.c" for name in ELF]
        sources += [f"src/{name}.c" for name in HOST]
        sources += [f"src/ui/html/{name}.c" for name in HTML]
        cc = os.environ.get("CC", "cc")
        flags = [cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-DZIRAN_NATIVE", "-Isrc"]
        helper = stage / "cache-retain"
        run([cc, "-std=c99", "-O2", "-o", str(helper), "src/compiler/tools/cache-retain.c"], cwd=stage)
        executable = output / "ziran-compile"
        env = dict(os.environ, MAKEFLAGS=f"-j{args.jobs}")

        def link(target, selected):
            units, flags_for_selection = sources, []
            if args.frontend:
                units = bootstrap.language_sources(sources, selected)
                flags_for_selection = bootstrap.selection_flags(selected)
            archives = [str(output / selected[name].ARCHIVE) for name in tools.link_order(selected)]
            # The cache keeps one set of flags per archive. Separate the two links.
            archive_cache = cache / ("compiler" if target == executable else "record-producer")
            run([str(helper), "python3", "tools/compiler-cache.py", str(archive_cache),
                 str(target), *flags, *flags_for_selection, "--", *units, "--link",
                 *archives, "-lm"], cwd=stage, env=env)
            target.chmod(0o755)

        if build_packages.keys() != packages.keys():
            # Keep source readers out of the compiler that executes the fixture.
            records = tools.load_module("library_records", compiler / "tools/library_records.py")
            records.HOST.parent.mkdir(exist_ok=True)
            link(records.HOST, build_packages)
            records.ensure(languages, portable=False)
        link(executable, packages)
        pins = module_pins(compiler_revision) if args.committed else {}
        if args.frontend:
            pins = {mount: pin for mount, pin in pins.items()
                    if any((compiler / mount).iterdir())}
        result = {"sdk": lock, "compiler_committed": bool(args.committed),
                  "compiler_revision": compiler_revision,
                  "module_pins": pins,
                  "frontend_pins": {path.split("/")[1]: pin for path, pin in pins.items()
                                    if path.startswith("frontends/")},
                  "compiler_sources_sha256": {
                      str(path.relative_to(compiler)): hashlib.sha256(path.read_bytes()).hexdigest()
                      for path in sorted(compiler.rglob("*"))
                      if path.is_file() and "__pycache__" not in path.parts},
                  "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
                  "frontends": {name: receipts[name] for name in packages},
                  "record_producer_only": sorted(build_packages.keys() - packages.keys()),
                  "frontend_boundaries_checked": True}
        if args.check:
            validator = build_validator(spec_stage, output)
            # Build an independent saved-image consumer from the same pinned SDK.
            runner = build_runner(stage, output, cache, helper,
                                  [flag for flag in flags if flag != "-DZIRAN_NATIVE"], core, env, languages)
            result["runner_sha256"] = {
                name: hashlib.sha256((output / name).read_bytes()).hexdigest()
                for name in (runner.name, "zx-modules.so", "zx-process.so", validator.name)}
            env = dict(os.environ, ZIRAN_ROOT=str(stage))
            env.pop("ZIRAN_PRELINK_READ", None)
            env.pop("ZIRAN_PRELINK_WRITE", None)
            # BUILD_DIR belongs to the SDK checkout launcher, not this standalone tool.
            env.pop("BUILD_DIR", None)
            # Each frontend package checks its fixtures against its language oracle.
            result["frontend_interoperability"] = {
                name: tools.verify_package(package, executable, runner, validator, output, env)
                for name, package in packages.items() if not args.frontend or name in args.frontend}
        if args.check and not args.frontend:
            # Runtime-loaded Lua chunks use a bridge outside the main executable.
            run([*flags, "-fsyntax-only", "src/compiler/frontends/lua/compile.c"], cwd=stage)
            result["lua_compiler_unit_checked"] = True
            check_registers(stage, output, flags[1:])
            result["native_registers_checked"] = True
            source = stage / "smoke.ts"
            source.write_text('import { print } from "ziran";\n'
                              'export function main() { print("compiler-extraction", 6 * 7); }\n')
            image = output / "smoke.zx"
            run([str(executable), "encode", str(source), "-o", str(image)], env=env)
            run([str(executable), "inspect", str(image), "--graph"], env=env,
                stdout=subprocess.DEVNULL)
            run([str(validator), str(image)])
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
