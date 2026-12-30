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
    verify_extensions(compiler, runner, output, env, results)
    verify_attributes(compiler, output, env, results)
    verify_type_imports(compiler, runner, output, env, results)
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
    ("/**\n * @param\n * {number} x\n * @param {string}\n * y\n */\nfunction f(x, y) {}", {}, []),
    ("/** @param {number}\n * * x */\nfunction f(x) {}", {}, []),
    ("/** @param *\n * {number} x */\nfunction f(x) {}", {}, ["7006@3:12"]),
    ("/** @param {*} x */ function f(x) {}", {}, []),
    ("// @ts-check\nfunction f() {return this.x}", {"checkJs": False}, ["2683@2:22"]),
    ("// @ts-nocheck\nfunction f() {return this.x}", {}, []),
    ("const a = 1; const f = a ? a && (a) : (x = 0) => x;", {}, []),
    ("const a = 1; const f = a ? !(a) : (x = 0) => x;", {}, []),
    ("let a = 1; const f = a ? a = (a) : (x = 0) => x;", {}, []),
    # Leading directives and syntax errors in JavaScript source.
    ("// @ts-check\nfunction id(x) { return x; }", {"checkJs": False}, ["7006@2:13"]),
    ("/* license */\n/// @TS-CHECK: yes\r\nfunction id(x) { return x; }",
     {"checkJs": False}, ["7006@3:13"]),
    ("// @ts-check\n// @ts-nocheck\nfunction id(x) { return x; }", {"checkJs": False}, []),
    ("/* @ts-check */\n// @ts-check-extra\nfunction id(x) { return x; }", {"checkJs": False}, []),
    ("const s = '// @ts-check';\n// @ts-check\nfunction id(x) { return x; }", {"checkJs": False}, []),
    ("// @ts-nocheck\nfunction id(x) { return x; }", {}, []),
    ("// @ts-nocheck\n// @ts-check\nfunction id(x) { return x; }", {}, ["7006@3:13"]),
    ("// @ts-nocheck\nconst f = (a): string => a;", {}, ["8010@2:16"]),
    ("function add(x: number): string {return x}", {}, ["8010@1:17", "8010@1:26"]),
    ("const f = (a?: number) => a;", {}, ["8009@1:13", "8010@1:16"]),
    ("let x: string = 1;", {}, ["8010@1:8"]),
    ("function foo<T>(x: T) {return x}", {}, ["8004@1:14", "8010@1:20"]),
    ("class C { value: number = 42; f(): number { return 1 } }", {}, ["8010@1:18", "8010@1:36"]),
    ("const box = { f(x): string {return x} };", {}, ["8010@1:21"]),
    ('import { type A } from "./lib";', {}, ["8006@1:10"]),
    ('import type { A } from "./lib";', {}, ["8006@1:1"]),
    ("const foo = 0; export { type foo };", {}, ["8006@1:25"]),
    ("const foo = 0; export type { foo };", {}, ["8006@1:16"]),
    ('import { type as alias } from "./lib"; void alias;', {}, []),
    ('import { type } from "./lib"; void type;', {}, []),
    ('import type from "./lib"; void type;', {}, []),
    ("const type = 1; export { type as alias };", {}, []),
    ("enum A {X}", {}, ["8006@1:6"]),
    ("interface A {}", {}, ["8006@1:11"]),
    ("type A = string;", {}, ["8008@1:6"]),
    ("class A { readonly x = 1 }", {}, ["8009@1:11"]),
    ("class A { override() {} static async run() {} }", {}, []),
    ("const f = true ? (x): string => x : null;", {}, ["8010@1:23"]),
    ("const f = true ? false ? 1 : (2) : (x = 0) => x;", {}, []),
    ("const a = 1; const f = a ? a ? a : (a) : (x = 0) => x;", {}, []),
    ("const a = 1; const f = a ? (a) : () => ({ a: 1 });", {}, []),
    ("/** @param {number} x */\nfunction id(x) { return x; }", {}, []),
)


def verify_check_js(compiler, output, env, results):
    with tempfile.TemporaryDirectory(dir=output) as folder:
        source = Path(folder) / "entry.js"
        config = source.with_name("tsconfig.json")
        source.with_name("lib.ts").write_text("export interface A {} export const type = 1; export default type;")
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


def verify_extensions(compiler, runner, output, env, results):
    with tempfile.TemporaryDirectory(dir=output) as folder:
        root = Path(folder)
        image = root / "entry.zx"
        def execute(name, source, expected):
            entry = root / name
            entry.write_text(source)
            subprocess.run([str(compiler), "source", str(entry), "-o", str(image)], env=env, check=True)
            actual = subprocess.check_output([str(runner), str(image)], env=env, text=True)
            if actual.strip() != expected:
                raise AssertionError((name, expected, actual))

        for ext, value in [("mts", 1), ("mjs", 2), ("cts", 3), ("ts", 4), ("tsx", 5)]:
            (root / ("unit." + ext)).write_text(f"export const value = {value};")
        execute("entry.ts", 'import { value as a } from "./unit.mjs"; '
                'import { value as b } from "./unit.cjs"; import { value as c } from "./unit.js"; '
                'console.log(a, b, c);', "1 3 4")
        (root / "unit.ts").unlink()
        execute("jsx.ts", 'import { value } from "./unit.js"; console.log(value);', "5")
        # Text in an element can start with a character that no name can have.
        execute("symbol.jsx", 'const a = 2; const v = () => <b>⌄ {a}</b>; console.log(a);', "2")
        execute("plain.mjs", 'import { value } from "./unit.mjs"; console.log(value);', "2")
        execute("dynamic.ts", 'import("./unit.mjs").then(m => console.log(m.value));', "2")
        (root / "tsconfig.json").write_text(json.dumps({"compilerOptions": {"checkJs": True}}))
        execute("checked.js", 'import { value } from "./unit.mjs"; console.log(value);', "1")
    results["extensions"] = {"cases": 5}


def verify_attributes(compiler, output, env, results):
    with tempfile.TemporaryDirectory(dir=output) as folder:
        root = Path(folder)
        (root / "unit.ts").write_text("export const value = 1;")
        (root / "data.json").write_text('{"value":1}')
        declaration = 'declare global { interface ImportAttributes { type: "json" | "text" } }'
        cases = [
            ("entry.ts", 'import "./unit" with { field: 0 };', ["2322", "2858"]),
            ("entry.ts", 'import "./unit" with { field: `text` };', ["2858"]),
            ("entry.ts", 'import "./unit" with { field: true };', ["2322", "2858"]),
            ("entry.ts", 'import "./unit" with { field: ["bad"] };', ["2322", "2858"]),
            ("entry.ts", 'import "./unit" with { type: "bad" };' + declaration, ["2322"]),
            ("entry.ts", declaration + 'import "./data.json" with { type: "json" };', []),
            ("entry.js", 'import "./unit" with { field: 0 };', ["1003"]),
            ("entry.js", 'function unused() { return import(); }', ["1109"]),
            ("entry.js", 'with (import.source()) {}', ["1109"]),
            ("entry.js", 'with ({}) { import.defer(); }', ["1109"]),
            ("entry.js", '"use strict"; with (import("unit")) {}', ["1101"]),
            ("entry.ts", 'with ({}) {}', ["1101", "2410"]),
            ("entry.js", 'import.source();', ["1109"]),
            ("entry.js", 'import.defer();', ["1109"]),
            ("entry.js", 'import("", {}, 1);', ["1005"]),
            ("entry.js", 'import(...[]);', ["1325"]),
            ("entry.js", 'import("", ...[]);', ["1325"]),
            ("entry.js", 'import.defer("", ...[]);', ["1325"]),
            ("entry.js", 'import("",); import((0, ""), {},);', []),
            ("entry.js", 'const o = {import(...args) {}}; o.import(); o.import(...[]);', []),
        ]
        for name, text, expected in cases:
            entry = root / name
            entry.write_text(text)
            run = subprocess.run([str(compiler), "check", str(entry)], env=env,
                                 capture_output=True, text=True)
            actual = re.findall(r": TS(\d+):", run.stderr)
            if run.returncode != int(bool(expected)) or actual != expected:
                raise AssertionError((text, expected, run.returncode, run.stderr))
    results["attributes"] = {"cases": len(cases)}


def verify_type_imports(compiler, runner, output, env, results):
    with tempfile.TemporaryDirectory(dir=output) as folder:
        root = Path(folder)
        entry = root / "entry.cts"
        image = root / "entry.zx"
        (root / "unit.mts").write_text('console.log("executed"); export const x: number = 2; '
                                       'export function foo(a: number): number {return a + 1;}')
        query = 'typeof import("./unit.mts")'
        options = '{ with: { "resolution-mode": "require" } }'
        entry.write_text('import type {} from "./unit.mts" with { "resolution-mode": "import" };'
                         f'type Value = typeof import("./unit.mts", {options}).x; '
                         'const value: Value = 10; console.log(value);')
        subprocess.run([str(compiler), "source", str(entry), "-o", str(image)], env=env, check=True)
        actual = subprocess.check_output([str(runner), str(image)], env=env, text=True)
        if actual.strip() != "10":
            raise AssertionError(("Type-only dependency executed", actual))
        cases = [
            (f'const invalid: {query}.x = "bad";', "2322"),
            (f'const invalid: {query}.foo = 1;', "2322"),
            (f'const invalid: {query} = {{x: "bad"}};', "2322"),
            ('type Missing = typeof import("./absent.mts");', "2307"),
            ('type Bad = typeof import("./unit.mts", {with: {"resolution-mode":"other"}});', "1453"),
            ('type Bad = typeof import("./unit.mts", {with: {"other":"require"}});', "1463"),
            ('import type * as unit from "./unit.mts"; console.log(unit.x);', "1361"),
        ]
        for text, code in cases:
            entry.write_text(text)
            image.unlink(missing_ok=True)
            run = subprocess.run([str(compiler), "source", str(entry), "-o", str(image)],
                                 env=env, capture_output=True, text=True)
            if run.returncode != 1 or f"TS{code}:" not in run.stderr or image.exists():
                raise AssertionError((text, code, run.returncode, run.stderr))
    results["typeImports"] = {"cases": 1 + len(cases)}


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
