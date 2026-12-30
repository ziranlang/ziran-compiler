#!/usr/bin/env python3
"""Build the Java parser archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "java"
CORE_CONTRACT = 1
MAKE_PREFIX = "JAVA_FRONTEND"
ARCHIVE = "libziran-java.a"
UNITS = ("parser.c",)
# Application images compile these sources separately from the host parser.
GUEST_SOURCES = ("numeric.c", "calendar.c")
# Kotlin uses the ones beside the record.
EXPORTS = (
    "java_calendar_source", "java_jdk_profile", "java_language", "java_monitor_source",
    "java_network_sources", "java_sdk_binary_name", "java_sdk_constant",
)
# Java expressions reuse the TypeScript package's lexer and precedence parser.
REQUIRES = ("typescript",)


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
