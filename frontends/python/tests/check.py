#!/usr/bin/env python3
"""Compare validated saved Python images with CPython and the SDK driver."""

from pathlib import Path
import subprocess

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def cpython_output(package, output, filename="main.py"):
    # -I -S keeps the oracle independent of site packages and the environment.
    return subprocess.check_output(["python3", "-I", "-S", str(package / "tests" / filename)],
                                   cwd=output, text=True)


FIXTURES = (
    ("python-frontend", "tests/main.py", cpython_output),
    ("python-output", "tests/output.py", lambda p, o: cpython_output(p, o, "output.py")),
    ("python-references", "tests/references.py", lambda p, o: cpython_output(p, o, "references.py")),
)


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    results = tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                         output, env)
    for name in ("python-output", "python-references"):
        size = (Path(output) / f"{name}.zx").stat().st_size
        if size >= 1024:
            raise AssertionError(f"{name} pulled in unused Python helpers ({size} bytes)")
    return results


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
