#!/usr/bin/env python3
"""Build the Pascal Script frontend archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "pascalscript"
CORE_CONTRACT = 1
MAKE_PREFIX = "PASCALSCRIPT_FRONTEND"
ARCHIVE = "libziran-pascalscript.a"
UNITS = ("ps_lexer.c", "ps_bindings.c", "parser.c")
GUEST_SOURCES = ()
EXPORTS = ("pascalscript_language", "ps_bindings_load", "ps_lex")
REQUIRES = ("typescript",)
FIXTURES = (
    ("pascalscript-frontend", "tests/loops.ps", lambda p, o: "sum=14, fact=120\n-2/-1\n"),
)


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
