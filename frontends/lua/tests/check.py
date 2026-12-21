#!/usr/bin/env python3
"""Check the Lua frontend's current contract through the standalone compiler and SDK driver.

Lua semantics live in the ziran/lua compatibility package. Until that package
restores Lua lowering, every Lua source must be rejected with the named
CompatibilityModuleUnavailable error rather than compiled through built-in
runtime policy."""

import argparse
import json
import os
from pathlib import Path
import subprocess

PACKAGE = Path(__file__).resolve().parent.parent
REJECTION = "CompatibilityModuleUnavailable: Lua support lives in ziran/lua"


def rejected(command, env, cwd=None):
    result = subprocess.run(command, env=env, cwd=cwd, capture_output=True, text=True)
    if result.returncode == 0 or REJECTION not in result.stderr:
        raise AssertionError(("Lua source was not rejected by name", result.returncode,
                              result.stdout[-800:], result.stderr[-800:]))
    return {"rejected": True, "diagnostic": REJECTION}


def verify(compiler, runner, validator, package, output, env):
    image = Path(output) / "lua-frontend.zx"
    image.unlink(missing_ok=True)
    result = rejected([str(compiler), "encode", str(package / "tests/main.lua"),
                       "-o", str(image)], env)
    if image.exists():
        raise AssertionError("rejected Lua source still wrote an image")
    return {"lua-frontend": result}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--validator", type=Path, help="unused; accepted for a uniform interface")
    parser.add_argument("--standalone", type=Path, help="unused; Lua writes no image")
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    output = PACKAGE / "build"
    output.mkdir(exist_ok=True)
    image = output / "lua-frontend-sdk.zx"
    image.unlink(missing_ok=True)
    env = dict(os.environ, MAKEFLAGS="-j1")
    receipt = {"sdk_driver": True, "fixtures": {"lua-frontend": rejected(
        [str(sdk / "ziran"), "build", str(PACKAGE / "tests/main.lua"), "--target", "zx",
         "-o", str(image)], env, cwd=sdk)}}
    if image.exists():
        raise AssertionError("rejected Lua source still wrote an image")
    (output / "sdk-verification.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt, indent=2))


if __name__ == "__main__":
    main()
