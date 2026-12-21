#!/usr/bin/env python3
"""Compare validated saved TypeScript and JavaScript images with recorded output and the SDK driver."""

from pathlib import Path
import subprocess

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
    for source in sorted((package / "tests/checking").glob("*.ts")):
        subprocess.run([str(compiler), "check", str(source)], env=env, check=True)
        results[source.stem] = {"checked": True}
    for source in sorted((package / "tests/reject").glob("*.ts")):
        expected = source.read_text().splitlines()[0].removeprefix("// ")
        image = output / "typescript-rejected.zx"
        try:
            result = subprocess.run([str(compiler), "encode", str(source), "-o", str(image)],
                                    env=env, text=True, capture_output=True)
            if result.returncode == 0 or expected not in result.stderr:
                raise AssertionError((source.name, expected, result.returncode, result.stderr))
            results[source.stem] = {"rejected": expected}
        finally:
            image.unlink(missing_ok=True)
    return results


if __name__ == "__main__":
    tools()["sdk_driver_main"](PACKAGE, FIXTURES, __doc__)
