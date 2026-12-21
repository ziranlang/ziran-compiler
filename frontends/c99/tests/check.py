#!/usr/bin/env python3
"""Compare validated saved C99 images with the host C compiler and the SDK driver."""

import os
from pathlib import Path
import subprocess
import tempfile

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def native_output(package, output):
    with tempfile.TemporaryDirectory(prefix="c99-oracle-", dir=output) as temporary:
        program = Path(temporary) / "main"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-O2", "-fno-builtin",
                        str(package / "tests/main.c"), "-o", str(program)], check=True)
        return subprocess.check_output([str(program)], text=True)


FIXTURES = (("c99-frontend", "tests/main.c", native_output),)


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    return tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                      output, env)


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
