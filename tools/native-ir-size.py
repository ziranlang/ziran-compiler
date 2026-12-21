#!/usr/bin/env python3
"""Stream generated LLVM and report function and basic-block line maxima."""
import argparse
import json
import re


def inspect(path):
    functions = []
    maximum_block = {"lines": 0}
    function = None
    block, block_lines = "entry", 0

    def finish_block():
        nonlocal maximum_block
        if block_lines > maximum_block["lines"]:
            maximum_block = {"function": function["name"], "block": block,
                             "lines": block_lines}

    with path.open() as stream:
        for line in stream:
            if line.startswith("define "):
                assert function is None
                function = {"name": re.search(r"@([^ (]+)", line).group(1), "lines": 1}
                block, block_lines = "entry", 0
            elif function is not None:
                function["lines"] += 1
                stripped = line.strip()
                if stripped == "}":
                    finish_block()
                    functions.append(function)
                    function = None
                elif re.match(r"^[A-Za-z0-9_.$-]+:", stripped):
                    finish_block()
                    block, block_lines = stripped.split(":", 1)[0], 0
                elif stripped and not stripped.startswith(";"):
                    block_lines += 1
    assert function is None, "unterminated LLVM function"
    ordered = sorted(functions, key=lambda item: item["lines"], reverse=True)
    return {"file": str(path), "bytes": path.stat().st_size, "functions": len(functions),
            "maximum_function": ordered[0] if ordered else None,
            "maximum_block": maximum_block, "largest_functions": ordered[:10],
            "line_measure": "function physical lines; block nonempty noncomment body lines"}


def inspect_units(directory):
    """Scan every emitted unit, including bodies outside the binding app.ll."""
    reports = [inspect(directory / name)
               for name in (directory / 'units.list').read_text().splitlines()]
    assert reports, 'empty native unit manifest'
    functions = [dict(function, file=report['file'])
                 for report in reports for function in report['largest_functions']]
    functions.sort(key=lambda function: function['lines'], reverse=True)
    blocks = [dict(report['maximum_block'], file=report['file']) for report in reports]
    return {'manifest': str(directory / 'units.list'), 'units': len(reports),
            'bytes': sum(report['bytes'] for report in reports),
            'functions': sum(report['functions'] for report in reports),
            'maximum_function': functions[0] if functions else None,
            'maximum_block': max(blocks, key=lambda block: block['lines']),
            'largest_functions': functions[:10],
            'line_measure': reports[0]['line_measure']}


if __name__ == "__main__":
    from pathlib import Path

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ir", type=Path, nargs='?')
    parser.add_argument('--units', type=Path, metavar='DIRECTORY',
                        help='scan all LLVM files named by DIRECTORY/units.list')
    args = parser.parse_args()
    if (args.ir is None) == (args.units is None):
        parser.error('choose one LLVM file or --units DIRECTORY')
    print(json.dumps(inspect_units(args.units) if args.units else inspect(args.ir), indent=2))
