#!/usr/bin/env python3
"""Compare validated saved TypeScript and JavaScript images with recorded output and the SDK driver."""

from pathlib import Path

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def recorded_output(package, output):
    return (package / "tests/main.expected").read_text()


def recorded_module_output(package, output):
    return (package / "tests/main.mjs.expected").read_text()


# TypeScript and JavaScript are checked separately: typed and untyped sources
# take different checking and lowering paths through the same package.
FIXTURES = (("typescript-frontend", "tests/main.ts", recorded_output),
            ("javascript-frontend", "tests/main.mjs", recorded_module_output))


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    return tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                      output, env)


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
