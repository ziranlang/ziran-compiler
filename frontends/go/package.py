#!/usr/bin/env python3
"""Build the Go frontend archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "go"
CORE_CONTRACT = 1
MAKE_PREFIX = "GO_FRONTEND"
ARCHIVE = "libziran-go.a"
UNITS = ("parser.c",)
GUEST_SOURCES = ()
EXPORTS = ("go_language",)
REQUIRES = ("typescript",)
FIXTURES = (
    ("go-frontend", "tests/main.go", lambda p, o: "sum 16 -3 14\n"),
)


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
