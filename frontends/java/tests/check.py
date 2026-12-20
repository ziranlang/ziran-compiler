#!/usr/bin/env python3
"""Compare a validated saved Java image with JDK21 and the actual SDK driver."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


def verify(compiler, runner, validator, package, output, env):
    fixture = package / "tests/Main.java"
    with tempfile.TemporaryDirectory(prefix="java-jdk-", dir=output) as temporary:
        subprocess.run(["javac", "--release", "21", "-d", temporary, str(fixture)],
                       check=True)
        expected = subprocess.check_output(["java", "-cp", temporary, "Main"], text=True)
    image = output / "java-frontend.zx"
    subprocess.run([str(compiler), "encode", str(fixture), "-o", str(image)],
                   env=env, check=True)
    return verify_image(image, runner, validator, env, expected)


def verify_image(image, runner, validator, env, expected):
    subprocess.run([str(validator), str(image)], check=True)
    actual = subprocess.check_output([str(runner), str(image)], env=env, text=True)
    if actual != expected:
        raise AssertionError((actual, expected))
    data = image.read_bytes()
    symbols = ["java_i32", "java_f32", "java_mul32"]
    for symbol in symbols:
        if symbol.encode("utf-16le") not in data:
            raise AssertionError("missing compiled Java numeric body: " + symbol)
    return {"matches_jdk": True, "saved_image_output": actual,
            "guest_bodies": symbols, "image_sha256": hashlib.sha256(data).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--validator", required=True, type=Path)
    args = parser.parse_args()
    sdk = args.sdk.resolve(strict=True)
    package = Path(__file__).resolve().parent.parent
    output = package / "build"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="java-jdk-", dir=output) as temporary:
        subprocess.run(["javac", "--release", "21", "-d", temporary,
                        str(package / "tests/Main.java")], check=True)
        expected = subprocess.check_output(["java", "-cp", temporary, "Main"], text=True)
    image = output / "java-sdk.zx"
    env = dict(os.environ, MAKEFLAGS="-j1")
    subprocess.run([str(sdk / "ziran"), "build", str(package / "tests/Main.java"),
                    "--target", "zx", "-o", str(image)], cwd=sdk, env=env, check=True)
    subprocess.run([str(args.validator.resolve()), str(image)], check=True)
    actual = subprocess.check_output([str(sdk / "ziran"), "run", str(image)],
                                     cwd=sdk, env=env, text=True)
    if actual != expected:
        raise AssertionError((actual, expected))
    data = image.read_bytes()
    for symbol in ("java_i32", "java_f32", "java_mul32"):
        if symbol.encode("utf-16le") not in data:
            raise AssertionError("missing Java guest body: " + symbol)
    receipt = {"sdk_driver": True, "matches_jdk": True, "saved_image_output": actual,
               "image_sha256": hashlib.sha256(data).hexdigest()}
    (output / "sdk-verification.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt, indent=2))


if __name__ == "__main__":
    main()
