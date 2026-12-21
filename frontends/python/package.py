#!/usr/bin/env python3
"""Build the Python frontend archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "python"
MAKE_PREFIX = "PYTHON_FRONTEND"
ARCHIVE = "libziran-python.a"
UNITS = (
    "parser.c",
)
GUEST_SOURCES = ()
EXPORTS = (
    "python_operator_guard", "python_parse", "python_parser_finish",
    "python_parser_wait", "python_read_script", "python_script_inputs",
    "python_write_script",
)
# Python lowers to generated TypeScript source parsed by that package.
REQUIRES = ("typescript",)


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
