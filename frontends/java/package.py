#!/usr/bin/env python3
"""Build the Java parser archive using this compiler's exact shared headers."""

import argparse
import hashlib
import json
import os
import shlex
from pathlib import Path
import subprocess
import types

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]


def load_module(name, path):
    module = types.ModuleType(name)
    module.__file__ = str(path)
    exec(compile(path.read_bytes(), str(path), "exec"), module.__dict__)
    return module


def load_checks():
    return load_module("java_frontend_checks", ROOT / "tests/check.py")


def build_archive(sdk, output, cache):
    """Compile against the supplied source tree, never a prebuilt parser ABI."""
    output, cache = Path(output).resolve(), Path(cache).resolve()
    output.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)
    (cache / "java-frontend.d").unlink(missing_ok=True)
    subprocess.run([
        "make", "-j1", "-B", "-f", str(ROOT / "frontend.mk"),
        f"JAVA_FRONTEND_ROOT={ROOT}", f"JAVA_FRONTEND_SDK={sdk}",
        f"JAVA_FRONTEND_BUILD={output}", f"JAVA_FRONTEND_CACHE={cache}",
    ], cwd=sdk, check=True)
    library = output / "libziran-java.a"
    definitions = subprocess.check_output(
        ["nm", "--defined-only", "--extern-only", str(library)], text=True)
    exports = [line.split()[-1] for line in definitions.splitlines()
               if len(line.split()) == 3]
    if exports != ["java_parse"]:
        raise AssertionError(f"unexpected Java parser exports: {exports}")
    imports = subprocess.check_output(["nm", "-u", str(library)], text=True)
    headers = (cache / "java-frontend.d").read_text()
    shared = sdk / "src/compiler/core/source.h"
    if str(shared) not in headers and "core/source.h" not in headers:
        raise AssertionError("archive dependency list omits shared source structs")
    # The depfile must also make a later shared-header edit rebuild the archive.
    command = ["make", "-j1", "-q", "-f", str(ROOT / "frontend.mk"),
               f"JAVA_FRONTEND_ROOT={ROOT}", f"JAVA_FRONTEND_SDK={sdk}",
               f"JAVA_FRONTEND_BUILD={output}", f"JAVA_FRONTEND_CACHE={cache}"]
    current = subprocess.run(command, cwd=sdk)
    if current.returncode != 0:
        raise AssertionError("fresh Java archive is unexpectedly out of date")
    before = shared.stat()
    try:
        os.utime(shared, None)
        changed = subprocess.run(command, cwd=sdk)
        if changed.returncode != 1:
            raise AssertionError("shared-header edit did not invalidate Java archive")
    finally:
        os.utime(shared, ns=(before.st_atime_ns, before.st_mtime_ns))
    dependencies = shlex.split(headers.replace("\\\n", " ").split(": ", 1)[1])
    dependency_hashes = {}
    for name in dependencies:
        path = Path(name)
        path = (path if path.is_absolute() else sdk / path).resolve()
        dependency_hashes[str(path.relative_to(sdk))] = hashlib.sha256(path.read_bytes()).hexdigest()
    return {
        "dependency_sha256": dependency_hashes,
        "exports": exports,
        "imports": sorted(line.split()[-1] for line in imports.splitlines()
                          if len(line.split()) == 2),
        "archive_sha256": hashlib.sha256(library.read_bytes()).hexdigest(),
        "shared_header_sha256": hashlib.sha256(shared.read_bytes()).hexdigest(),
        "shared_header_rebuild_checked": True,
        "host_sources": ["frontends/java/parser.c"],
        "guest_sources": ["frontends/java/numeric.c"],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--committed", action="store_true")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build = load_module("compiler_build", COMPILER / "tools/standalone.py")
    if args.check:
        # The normal standalone link consumes this archive, excludes parser.c,
        # and checks Java/JDK, TypeScript, Object, Math and Lua consumers.
        subprocess.run([
            "python3", str(COMPILER / "tools/standalone.py"), "--sdk", str(args.sdk),
            "--jobs", str(args.jobs), "--check",
            *(["--committed"] if args.committed else []),
        ], check=True)
        return
    with build.staged_sources(args.sdk, committed=args.committed) as snapshot:
        stage, compiler, _, lock, revision, cache = snapshot
        package = build.load_package(compiler / "frontends/java")
        output = ROOT / "build"
        receipt = package.build_archive(stage, output, cache / "java")
        receipt.update(compiler_revision=revision, compiler_committed=args.committed,
                       sdk=lock)
        (output / "verification.json").write_text(json.dumps(receipt, indent=2) + "\n")
        print(json.dumps(receipt, indent=2))


if __name__ == "__main__":
    main()
