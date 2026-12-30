#!/usr/bin/env python3
"""Build the C99 frontend archive using this compiler's exact shared headers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
COMPILER = ROOT.parents[1]
NAME = "c99"
CORE_CONTRACT = 1
MAKE_PREFIX = "C99_FRONTEND"
ARCHIVE = "libziran-c99.a"
UNITS = (
    "lexer.c", "preproc.c", "parser.c", "types.c", "lower.c", "machine.c",
)
GUEST_SOURCES = ()
EXPORTS = (
    "c99_align", "c99_compatible_type", "c99_complete_record", "c99_difference_type",
    "c99_error", "c99_free_headers", "c99_frontend", "c99_function_index",
    "c99_host_type", "c99_int_type", "c99_integer_literal", "c99_is_arithmetic",
    "c99_is_complex", "c99_is_integer", "c99_is_scalar", "c99_is_wide_integer",
    "c99_lex", "c99_lex_one", "c99_lower", "c99_machine_free", "c99_machine_layouts",
    "c99_machine_unit", "c99_main_arguments", "c99_new_type", "c99_number_token",
    "c99_only_reads", "c99_parse", "c99_prepare", "c99_preprocess", "c99_print_program",
    "c99_promote", "c99_reach_local", "c99_scalar", "c99_size_type", "c99_sizeof",
    "c99_string_initializer", "c99_text_reader", "c99_usual", "c99_width",
)
# C99 needs only the neutral compiler core, never another frontend.
REQUIRES = ()


if __name__ == "__main__":
    tools = COMPILER / "tools/frontend_package.py"
    loader = {"__name__": "frontend_package", "__file__": str(tools)}
    exec(compile(tools.read_bytes(), str(tools), "exec"), loader)
    loader["package_main"](ROOT, __doc__)
