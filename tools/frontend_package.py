#!/usr/bin/env python3
"""Build and verify one frontend source package against exact shared headers.

Each package under ``frontends/<name>/`` declares its host translation units,
its exact public exports and the other frontend packages it may import from.
The archive is always rebuilt from the consumer's sources: frontend archives
depend on the compiler's private ``Frontend``, ``Source`` and ``Node`` layouts,
so there is no stable binary ABI and no prebuilt archive is ever reused.
"""

import hashlib
import os
import re
from pathlib import Path
import shlex
import subprocess
import types

COMPILER = Path(__file__).resolve().parent.parent
FRONTENDS = COMPILER / "frontends"
# Every frontend reaches the compiler through this contract header.
SHARED_HEADER = "src/compiler/core/source.h"


def load_module(name, path):
    module = types.ModuleType(name)
    module.__file__ = str(path)
    exec(compile(path.read_bytes(), str(path), "exec"), module.__dict__)
    return module


def load_package(name, frontends=FRONTENDS):
    return load_module(f"{name}_frontend", Path(frontends) / name / "package.py")


def verify_package(package, compiler, runner, validator, output, env):
    # Packages with SDK-only tests/check.py declare standalone fixtures directly.
    if hasattr(package, "FIXTURES"):
        return verify_fixtures(package.ROOT, package.FIXTURES, compiler, runner, validator,
                               output, env)
    checks = load_module(f"{package.NAME}_frontend_checks", package.ROOT / "tests/check.py")
    return checks.verify(compiler, runner, validator, package.ROOT, output, env)


def depfile_paths(text):
    """Return prerequisites from one or more concatenated Make rules."""
    paths = []
    for rule in text.replace("\\\n", " ").splitlines():
        if ": " not in rule:
            continue
        for name in shlex.split(rule.split(": ", 1)[1]):
            if name not in paths:
                paths.append(name)
    return paths


def make_command(package, sdk, output, cache):
    prefix = package.MAKE_PREFIX
    return ["make", "-j1", "-f", str(package.ROOT / "frontend.mk"),
            f"{prefix}_ROOT={package.ROOT}", f"{prefix}_SDK={sdk}",
            f"{prefix}_BUILD={output}", f"{prefix}_CACHE={cache}"]


def symbols(arguments):
    return subprocess.check_output(["nm", *arguments], text=True).splitlines()


def check_contract(package, compiler):
    header = compiler / "core/language.h"
    versions = re.findall(r"^#define ZIRAN_FRONTEND_CORE_CONTRACT ([1-9][0-9]*)$",
                          header.read_text(), re.MULTILINE)
    if len(versions) != 1:
        raise ValueError(f"expected one frontend core contract version in {header}")
    version = int(versions[0])
    required = getattr(package, "CORE_CONTRACT", None)
    if type(required) is not int or required != version:
        raise ValueError(f"{package.NAME} requires core contract {required!r}, "
                         f"compiler provides {version}")
    return version


def module_imports(package, imports, headers):
    """Check module APIs separately from frontend-to-frontend dependencies."""
    declared = getattr(package, "MODULE_IMPORTS", {})
    for header, names in declared.items():
        if header not in headers:
            raise AssertionError(f"{package.NAME} archive dependencies omit {header}")
        missing = sorted(set(names) - set(imports))
        if missing:
            raise AssertionError(f"{package.NAME} missing imports from {header}: {missing}")
    return declared


def build_archive(package, sdk, output, cache):
    """Compile the package against ``sdk`` and record its exact interface."""
    sdk, output, cache = Path(sdk).resolve(), Path(output).resolve(), Path(cache).resolve()
    contract = check_contract(package, sdk / "src/compiler")
    output.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)
    depfile = cache / f"{package.NAME}-headers.d"
    depfile.unlink(missing_ok=True)
    command = make_command(package, sdk, output, cache)
    subprocess.run([*command[:2], "-B", *command[2:]], cwd=sdk, check=True)
    library = output / package.ARCHIVE
    exports = sorted(line.split()[-1] for line in symbols(
        ["--defined-only", "--extern-only", str(library)]) if len(line.split()) == 3)
    if exports != sorted(package.EXPORTS):
        missing = sorted(set(package.EXPORTS) - set(exports))
        extra = sorted(set(exports) - set(package.EXPORTS))
        raise AssertionError(f"{package.NAME} frontend exports differ from its contract: "
                             f"missing {missing}, unexpected {extra}")
    imports = sorted({line.split()[-1] for line in symbols(["-u", str(library)])
                      if len(line.split()) == 2})
    dependencies = depfile_paths(depfile.read_text())
    resolved = [(Path(name) if Path(name).is_absolute() else sdk / name).resolve()
                for name in dependencies]
    shared = sdk / SHARED_HEADER
    if shared.resolve() not in resolved:
        raise AssertionError(f"{package.NAME} archive dependencies omit {SHARED_HEADER}")
    # A fresh archive is current; editing a shared header must invalidate it.
    if subprocess.run([*command[:2], "-q", *command[2:]], cwd=sdk).returncode != 0:
        raise AssertionError(f"fresh {package.NAME} archive is unexpectedly out of date")
    before = shared.stat()
    try:
        os.utime(shared, None)
        if subprocess.run([*command[:2], "-q", *command[2:]], cwd=sdk).returncode != 1:
            raise AssertionError(f"shared-header edit did not invalidate {package.NAME} archive")
    finally:
        os.utime(shared, ns=(before.st_atime_ns, before.st_mtime_ns))
    return {
        "core_contract": contract,
        "archive": package.ARCHIVE,
        "archive_sha256": hashlib.sha256(library.read_bytes()).hexdigest(),
        "dependency_sha256": {
            str(path.relative_to(sdk)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in resolved},
        "exports": exports,
        "imports": imports,
        "module_imports": module_imports(package, imports,
                                         {str(path.relative_to(sdk)) for path in resolved}),
        "requires": list(package.REQUIRES),
        "shared_header_sha256": hashlib.sha256(shared.read_bytes()).hexdigest(),
        "shared_header_rebuild_checked": True,
        "host_sources": [f"frontends/{package.NAME}/{unit}" for unit in package.UNITS],
        "guest_sources": [f"frontends/{package.NAME}/{unit}" for unit in package.GUEST_SOURCES],
    }


def check_boundaries(receipts):
    """Reject undeclared symbol or header dependencies between frontends."""
    for name, receipt in receipts.items():
        allowed = set(receipt["requires"])
        for other, foreign in receipts.items():
            if other == name or other in allowed:
                continue
            shared = sorted(set(receipt["imports"]) & set(foreign["exports"]))
            if shared:
                raise AssertionError(f"{name} frontend imports {other} symbols: {shared}")
            prefix = f"src/compiler/frontends/{other}/"
            headers = sorted(path for path in receipt["dependency_sha256"]
                             if path.startswith(prefix))
            if headers:
                raise AssertionError(f"{name} frontend includes {other} sources: {headers}")
    return True


def link_order(packages):
    """Order archives so each one precedes the packages it imports from."""
    finished, visiting = [], set()

    def visit(name):
        if name in finished:
            return
        if name in visiting:
            raise ValueError(f"frontend package cycle through {name}")
        visiting.add(name)
        for required in packages[name].REQUIRES:
            if required not in packages:
                raise ValueError(f"{name} frontend requires missing package {required}")
            visit(required)
        visiting.discard(name)
        finished.append(name)

    for name in sorted(packages):
        visit(name)
    # Requirements finish first; a static link needs their importers first.
    return finished[::-1]


def package_main(root, description):
    """Command-line entry point shared by each frontend's package.py."""
    import argparse
    import json

    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--committed", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--build-dir", type=Path, default=root / "build",
                        help="archive and receipt directory; default: the package's build/")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    standalone = COMPILER / "tools/standalone.py"
    if args.check:
        # Link the selected dependency closure and run only this package’s oracle.
        subprocess.run(["python3", str(standalone), "--sdk", str(args.sdk),
                        "--jobs", str(args.jobs), "--check", "--frontend", root.name,
                        *(["--build-dir", str(args.build_dir)]
                          if args.build_dir != root / "build" else []),
                        *(["--committed"] if args.committed else [])], check=True)
        return
    build = load_module("compiler_build", standalone)
    with build.staged_sources(args.sdk, committed=args.committed, frontends=[root.name]) as snapshot:
        stage, compiler, _, lock, revision, cache = snapshot
        tools = build.load_tools(compiler)
        staged = tools.load_package(root.name)
        output = args.build_dir.resolve()
        receipt = tools.build_archive(staged, stage, output, cache / root.name)
        if args.committed:
            receipt["frontend_pin"] = build.frontend_pins(revision).get(root.name)
        receipt.update(compiler_revision=revision, compiler_committed=args.committed,
                       sdk=lock)
        (output / "verification.json").write_text(json.dumps(receipt, indent=2) + "\n")
        print(json.dumps(receipt, indent=2))


def verify_image(image, runner, validator, env, expected):
    """Validate a saved image independently and compare its execution output."""
    subprocess.run([str(validator), str(image)], check=True)
    # Match a direct POSIX launch. The process service reads /proc/self/cmdline,
    # so the runner path must not become an extra argument of the application.
    with Path(image).open("rb") as stream:
        fd = stream.fileno()
        actual = subprocess.check_output([str(image)], executable=str(runner),
                                         pass_fds=(fd,), text=True,
                                         env=dict(env, ZIRAN_RUN_IMAGE_FD=str(fd)))
    if actual != expected:
        raise AssertionError((str(image), actual, expected))
    return {"matches_oracle": True, "saved_image_output": actual,
            "image_sha256": hashlib.sha256(Path(image).read_bytes()).hexdigest()}


def verify_fixtures(package, fixtures, compiler, runner, validator, output, env):
    """Compile each fixture with the standalone compiler and check its image."""
    results = {}
    for name, source, oracle in fixtures:
        expected = oracle(package, Path(output))
        image = Path(output) / f"{name}.zx"
        subprocess.run([str(compiler), "encode", str(package / source), "-o", str(image)],
                       env=env, check=True)
        results[name] = verify_image(image, runner, validator, env, expected)
    return results


def sdk_driver_main(package, fixtures, description):
    """Check fixtures through the SDK's ``ziran`` driver, optionally comparing
    image bytes with the standalone compiler's images for the same sources."""
    import argparse
    import json

    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--validator", required=True, type=Path)
    parser.add_argument("--standalone", type=Path,
                        help="standalone compiler build/ holding the same fixtures' images")
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    output = package / "build"
    output.mkdir(exist_ok=True)
    env = dict(os.environ, MAKEFLAGS="-j1")
    receipt = {"sdk_driver": True, "fixtures": {}}
    for name, source, oracle in fixtures:
        expected = oracle(package, output)
        image = output / f"{name}-sdk.zx"
        subprocess.run([str(sdk / "ziran"), "build", str(package / source),
                        "--target", "zx", "-o", str(image)], cwd=sdk, env=env, check=True)
        subprocess.run([str(args.validator.resolve()), str(image)], check=True)
        actual = subprocess.check_output([str(sdk / "ziran"), "run", str(image)],
                                         cwd=sdk, env=env, text=True)
        if actual != expected:
            raise AssertionError((name, actual, expected))
        result = {"matches_oracle": True, "saved_image_output": actual,
                  "image_sha256": hashlib.sha256(image.read_bytes()).hexdigest()}
        if args.standalone:
            standalone = (args.standalone / f"{name}.zx").read_bytes()
            result["standalone_image_identical"] = standalone == image.read_bytes()
            if not result["standalone_image_identical"]:
                raise AssertionError(f"{name}: SDK and standalone images differ")
        receipt["fixtures"][name] = result
    (output / "sdk-verification.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt, indent=2))
