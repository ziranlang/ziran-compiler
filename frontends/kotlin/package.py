#!/usr/bin/env python3
"""Build the Kotlin frontend archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "kotlin"
CORE_CONTRACT = 1
MAKE_PREFIX = "KOTLIN_FRONTEND"
ARCHIVE = "libziran-kotlin.a"
UNITS = ("parser.c", "script.c")
GUEST_SOURCES = ()
EXPORTS = ("kotlin_language", "kotlin_package_parse", "kotlin_parse")
REQUIRES = ("typescript",)
FIXTURES = (
    ("kotlin-shared-jvm", "tests/SharedJvm.kt",
     lambda p, o: "true\n2024-03-01\nwaozi.xyz\nandroid.view.View$MeasureSpec\n3\n"),
    ("kotlin-frontend", "tests/Division.kt",
     lambda p, o: "2h 5m\n0h 59m\n2\n-3 -3 3 0\n8\n-3\n3\n-2147483648\n2500000000\n"
                  "3.5 -3.5 3.5 3.5\nzero\n"),
    ("kotlin-script", "tests/Hours.kts", lambda p, o: "420\n"),
)


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
