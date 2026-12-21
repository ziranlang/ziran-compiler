#!/usr/bin/env python3
"""Compare validated saved Python images with CPython and the SDK driver."""

from pathlib import Path
import subprocess

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def cpython_output(package, output):
    # -I -S keeps the oracle independent of site packages and the environment.
    return subprocess.check_output(["python3", "-I", "-S", str(package / "tests/main.py")],
                                   cwd=output, text=True)


FIXTURES = (("python-frontend", "tests/main.py", cpython_output),)


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    return tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                      output, env)


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
