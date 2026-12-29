#!/usr/bin/env python3
"""Compare validated saved TypeScript and JavaScript images with recorded output and the SDK driver."""

import json
from pathlib import Path
import re
import subprocess
import tempfile

PACKAGE = Path(__file__).resolve().parent.parent
TOOLS = PACKAGE.parents[1] / "tools/frontend_package.py"


def recorded_output(package, output):
    return (package / "tests/main.expected").read_text()


def recorded_module_output(package, output):
    return (package / "tests/main.mjs.expected").read_text()


# TypeScript and JavaScript are checked separately: typed and untyped sources
# take different checking and lowering paths through the same package.
FIXTURES = (("typescript-frontend", "tests/main.ts", recorded_output),
            ("javascript-frontend", "tests/main.mjs", recorded_module_output),
            ("typescript-escapes", "tests/escapes.ts",
             lambda package, output: (package / "tests/escapes.expected").read_text()),
            ("typescript-default-properties", "tests/default-properties.ts",
             lambda package, output: (package / "tests/default-properties.expected").read_text()),
            ("typescript-jsx-lookahead", "tests/lookahead.tsx",
             lambda package, output: (package / "tests/lookahead.expected").read_text()))


def tools():
    module = {"__name__": "frontend_package", "__file__": str(TOOLS)}
    exec(compile(TOOLS.read_bytes(), str(TOOLS), "exec"), module)
    return module


def verify(compiler, runner, validator, package, output, env):
    results = tools()["verify_fixtures"](package, FIXTURES, compiler, runner, validator,
                                        output, env)
    verify_diagnostics(compiler, package, output, env, results)
    verify_check_js(compiler, output, env, results)
    return results


# Compare every code and location, including the cases with no diagnostics.
# The oracle is TypeScript 7.0.2 with this same project configuration.
JS_CHECKS = (
    ("/** @typedef {number} N @param {N} x */ function id(x) { return x; }", {}, []),
    ("/** @param x {number} */ function id(x) { return x; }", {}, []),
    ("/** @param {number} a */ var f = a => a, g = b => b;", {}, ["7006@1:46"]),
    ("/** @param {number} x */ function f(x) { return () => this.x; }", {}, ["2683@1:55"]),
    ("function Box() { this.x = 1; this.y = 2; }", {}, ["2683@1:18", "2683@1:30"]),
    ("function capture() { return () => this.x; }", {}, ["2683@1:35"]),
    ("/** @this {{x:number}} */ function read() { return this.x; }", {}, []),
    ("/** @constructor */ function Box() { this.x = 1; }", {}, ["2683@1:38"]),
    ("class Box { x = 1; read() { return this.x; } }", {}, []),
    ("const box = { x: 1, read() { return this.x; } };", {}, []),
    ("/** @param {number} x */ function sum(x, y) { return x + y; }", {}, ["7006@1:42"]),
    ("/** @param {{n: number}} x */ const read = x => x.n;", {}, []),
    ("/** @param {number} [x] */ function read(x) { return x; }", {}, []),
    ("function read(/** @type {number} */ x) { return x; }", {}, []),
    ("function read(x = 2) { return x; }", {}, []),
    ("class Box { setValue(x) {} }", {}, ["7006@1:22"]),
    ("function collect(...args) {}", {}, ["7019@1:18"]),
    ("function f(x) { this.x = x; }", {"checkJs": False}, []),
    ("function f(x) { this.x = x; }", {"strict": False}, []),
    ("function f(x) { this.x = x; }", {"noImplicitAny": False}, ["2683@1:17"]),
    ("function f(x) { this.x = x; }", {"noImplicitThis": False}, ["7006@1:12"]),
)


def verify_check_js(compiler, output, env, results):
    with tempfile.TemporaryDirectory(dir=output) as folder:
        source = Path(folder) / "entry.js"
        config = source.with_name("tsconfig.json")
        for text, overrides, expected in JS_CHECKS:
            options = dict(strict=True, checkJs=True, allowJs=True, noEmit=True,
                           lib=["ESNext"], types=[], target="ESNext", module="ESNext",
                           moduleResolution="bundler")
            options.update(overrides)
            config.write_text(json.dumps({"compilerOptions": options, "files": [source.name]}))
            source.write_text(text + "\n")
            run = subprocess.run([str(compiler), "check", str(source)], env=env,
                                 capture_output=True, text=True)
            errors = re.findall(r":(\d+):(\d+): TS(\d+):", run.stderr)
            actual = [f"{code}@{line}:{column}" for line, column, code in errors]
            if run.returncode != int(bool(expected)) or actual != expected:
                raise AssertionError((text, options, expected, run.returncode, run.stderr))
    results["checkJs"] = {"cases": len(JS_CHECKS)}


def rejected_sources(package, output):
    yield from sorted((package / "tests/reject").glob("*.ts"))
    # Keep malformed syntax and exact line endings out of the formatter's TypeScript inputs.
    with tempfile.TemporaryDirectory(dir=output) as folder:
        for name, text in (
            ("empty-query.ts", "declare function f<T>(): T;\ntype A = typeof f<>;"),
            ("reserved-parameter.ts", "type Broken<out in> = {};"),
            ("reserved-variance-class.ts", "type A<out class> = {};"),
            ("diagnostic-columns.ts", "const x = \"\U0001F408\"; missing; nextValue;\r\n"
             "foo; bar;\rquux;\nlast;\u2028after;\u2029another;"),
            ("reserved-variance-default.ts", "type T<out default> = {};"),
            ("reserved-variance-typeof.ts", "type T<out typeof> = {};"),
        ):
            source = Path(folder) / name
            source.write_text(text + "\n")
            yield source


def verify_diagnostics(compiler, package, output, env, results):
    # Preserve source positions for fixtures compared with the pinned tsc.
    expectations = {}
    for row in (package / "tests/reject.expected").read_text().splitlines():
        name, *diagnostics = row.split()
        if not diagnostics or name in expectations:
            raise AssertionError(row)
        expectations[name] = diagnostics
    for source in sorted((package / "tests/checking").glob("*.ts")):
        subprocess.run([str(compiler), "check", str(source)], env=env, check=True)
        results[f"{source.parent.name}/{source.stem}"] = {"checked": True}
    for source in rejected_sources(package, output):
        expected = expectations.pop(source.name, None)
        if expected is None:
            first = source.read_text().splitlines()[0]
            if not re.fullmatch(r"// TS[0-9]+", first):
                raise AssertionError(f"Missing diagnostic expectation for {source.name}")
            expected = first[3:]
        image = output / "typescript-rejected.zx"
        try:
            result = subprocess.run([str(compiler), "encode", str(source), "-o", str(image)],
                                    env=env, text=True, capture_output=True)
            errors = re.findall(r":(\d+):(\d+): (TS\d+):", result.stderr)
            actual = [f"{code}@{line}:{column}" for line, column, code in errors]
            matches = (expected == actual if isinstance(expected, list)
                       else any(code == expected for _, _, code in errors))
            if result.returncode != 1 or not matches:
                raise AssertionError((source.name, expected, result.returncode, result.stderr))
            results[f"{source.parent.name}/{source.stem}"] = {"rejected": expected}
        finally:
            image.unlink(missing_ok=True)
    if expectations:
        raise AssertionError(f"Missing reject fixtures: {sorted(expectations)}")


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
