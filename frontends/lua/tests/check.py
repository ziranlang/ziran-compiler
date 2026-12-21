#!/usr/bin/env python3
"""Compare self-contained saved Lua images with the independent Lua 5.1 oracle.

Set LUA_ORACLE to an installed Lua 5.1 executable; the default is lua5.1.
The image includes ziran/lua compiled to ordinary ZX01 operations.
"""

import os
from pathlib import Path
import subprocess

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def lua_output(package, output):
    return subprocess.check_output(
        [os.environ.get("LUA_ORACLE", "lua5.1"), str(package / "tests/main.lua")],
        cwd=output, text=True)


FIXTURES = (("lua-frontend", "tests/main.lua", lua_output),)


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    return tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                      output, env)


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
