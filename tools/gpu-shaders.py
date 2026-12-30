#!/usr/bin/env python3
"""Compile the shaders of --gpu, src/compiler/gpu/shaders/NAME.comp, into NAME.h.

The headers are committed, so building Ziran needs neither this script nor a shader
compiler. Run it after changing a .comp file or a .glsl file that one includes:

    python3 src/compiler/tools/gpu-shaders.py          # what changed
    python3 src/compiler/tools/gpu-shaders.py --check  # name what is out of date

Shaders are GLSL 4.60 for Vulkan 1.3. The compiler is glslang at the commit below, built
once into the user's cache with CMake and a C++ compiler. The same sources give the same
headers on every computer; --check --compile proves it by compiling everything again.
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
SHADERS = ROOT / "gpu/shaders"
REPOSITORY = "https://github.com/KhronosGroup/glslang"
VERSION = "16.2.0"
COMMIT = "f0bd0257c308b9a26562c1a30c4748a0219cc951"  # tag vulkan-sdk-1.4.341.0
OPTIONS = ["-V", "-g0", "--target-env", "vulkan1.3", "-S", "comp"]
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)

STORAGE_BUFFER, PUSH_CONSTANT = 12, 9


def run(command, **options):
    result = subprocess.run([str(word) for word in command], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, **options)
    if result.returncode:
        sys.exit(f"{' '.join(str(word) for word in command)}\n{result.stdout.rstrip()}")
    return result.stdout


def shader_compiler():
    """Return the pinned glslang, building it when the cache has none."""
    cache = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "ziran/glslang"
    binary = cache / COMMIT / "glslang"
    if not binary.is_file():
        for tool in ("git", "cmake"):
            if not shutil.which(tool):
                sys.exit(f"building the shader compiler needs {tool}")
        cache.mkdir(parents=True, exist_ok=True)
        print(f"building glslang {VERSION} into {binary.parent}", file=sys.stderr)
        with tempfile.TemporaryDirectory(dir=cache, prefix="build-") as folder:
            source, objects = Path(folder) / "source", Path(folder) / "objects"
            run(["git", "init", "-q", source])
            # Git verifies that the files are those of the commit.
            run(["git", "-C", source, "fetch", "-q", "--depth", "1", REPOSITORY, COMMIT])
            run(["git", "-C", source, "checkout", "-q", "--detach", COMMIT])
            run(["cmake", "-S", source, "-B", objects, "-DCMAKE_BUILD_TYPE=Release",
                 "-DENABLE_OPT=OFF", "-DENABLE_HLSL=OFF", "-DGLSLANG_TESTS=OFF",
                 "-DBUILD_EXTERNAL=OFF"])
            run(["cmake", "--build", objects, "--target", "glslang-standalone",
                 "--parallel", str(min(8, os.cpu_count() or 1))])
            binary.parent.mkdir(exist_ok=True)
            built = binary.with_suffix(f".{os.getpid()}")
            shutil.copy2(objects / "StandAlone/glslang", built)
            os.replace(built, binary)
    if f"Glslang Version: 11:{VERSION}" not in run([binary, "--version"]):
        sys.exit(f"{binary} is not glslang {VERSION}; delete it and run this again")
    return binary


def sources(shader):
    """Return the shader and every file it includes, each once."""
    found, waiting = [], [shader]
    while waiting:
        path = waiting.pop(0)
        if path in found:
            continue
        found.append(path)
        for name in INCLUDE.findall(path.read_text()):
            included = SHADERS / name
            if not included.is_file():
                sys.exit(f"{path}: no {included}")
            waiting.append(included)
    return found


def fingerprint(shader):
    digest = hashlib.sha256(" ".join([COMMIT, *OPTIONS]).encode())
    for path in sources(shader):
        content = path.read_bytes()
        digest.update(f"\0{path.name}\0{len(content)}\0".encode() + content)
    return digest.hexdigest()


def reflect(name, words):
    """Return the storage buffers, push constant bytes and use of subgroups."""
    if words[0] != 0x07230203:
        sys.exit(f"{name}: not SPIR-V")
    decorations, offsets, types, variables = {}, {}, {}, []
    constants, subgroups, at = {}, False, 5
    while at < len(words):
        length, opcode = words[at] >> 16, words[at] & 0xffff
        operands = words[at + 1:at + length]
        if opcode == 17 and 61 <= operands[0] <= 68:  # OpCapability GroupNonUniform*
            subgroups = True
        elif opcode == 71:  # OpDecorate
            decorations.setdefault(operands[0], {})[operands[1]] = operands[2:]
        elif opcode == 72 and operands[2] == 35:  # OpMemberDecorate Offset
            offsets.setdefault(operands[0], {})[operands[1]] = operands[3]
        elif opcode == 43:  # OpConstant
            constants[operands[1]] = operands[2]
        elif 19 <= opcode <= 33:  # types
            types[operands[0]] = (opcode, operands[1:])
        elif opcode == 59:  # OpVariable
            variables.append((operands[0], operands[1], operands[2]))
        at += length

    def size(kind):
        opcode, operands = types[kind]
        if opcode in (21, 22):  # integer, float
            return operands[0] // 8
        if opcode == 23:  # vector
            return size(operands[0]) * operands[1]
        if opcode == 28:  # array
            return decorations[kind][6][0] * constants[operands[1]]
        if opcode == 30:  # structure
            return max(offsets[kind][i] + size(member) for i, member in enumerate(operands))
        sys.exit(f"{name}: push constants hold an unexpected type")

    bindings, push = [], 0
    for pointer, variable, storage in variables:
        if storage == STORAGE_BUFFER:
            if decorations[variable][34] != [0]:
                sys.exit(f"{name}: buffers belong in set 0")
            bindings.append(decorations[variable][33][0])
        elif storage == PUSH_CONSTANT:
            push = size(types[pointer][1][1])
        elif storage in (0, 2):  # images and uniform blocks
            sys.exit(f"{name}: only storage buffers and push constants are supported")
    if sorted(bindings) != list(range(len(bindings))):
        sys.exit(f"{name}: buffer bindings must be 0 to {len(bindings) - 1}, each once")
    return len(bindings), (push + 3) // 4 * 4, subgroups


def compile_shader(compiler, shader, validator):
    with tempfile.TemporaryDirectory() as folder:
        output = Path(folder) / "shader.spv"
        run([compiler, *OPTIONS, f"-I{SHADERS}", "-o", output, shader])
        if validator:
            run([validator, "--target-env", "vulkan1.3", output])
        data = output.read_bytes()
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    name = shader.stem
    buffers, push, subgroups = reflect(name, words)
    lines = [f"/* From {shader.name} by tools/gpu-shaders.py. Do not edit.",
             f" * Sources {fingerprint(shader)} */",
             "/* clang-format off */",
             f"static const uint32_t gpu_{name}_words[] = {{"]
    for start in range(0, len(words), 8):
        lines.append("  " + " ".join(f"0x{word:08x}," for word in words[start:start + 8]))
    lines += ["};",
              f"static const GpuShader gpu_{name}_shader = {{",
              f'  "{name}", gpu_{name}_words, {len(words)}, {buffers}, {push}, {int(subgroups)}}};',
              "/* clang-format on */"]
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("names", nargs="*", help="only these shaders, compiled even if current")
    parser.add_argument("--check", action="store_true", help="write nothing, name what is out of date")
    parser.add_argument("--compile", action="store_true", help="with --check, compile and compare")
    parser.add_argument("--validator", help="also check the result with this spirv-val")
    options = parser.parse_args()
    shaders = sorted(SHADERS.glob("*.comp"))
    unknown = set(options.names) - {shader.stem for shader in shaders}
    if unknown:
        parser.error(f"no shader is named {', '.join(sorted(unknown))}")
    if options.names:
        shaders = [shader for shader in shaders if shader.stem in options.names]
    compiler, stale = None, []
    for shader in shaders:
        header = shader.with_suffix(".h")
        old = header.read_text() if header.is_file() else ""
        current = f"Sources {fingerprint(shader)} */" in old
        everything = options.compile or options.validator or (options.names and not options.check)
        if current and not everything:
            continue
        if options.check and not options.compile:
            stale.append(shader.stem)
            continue
        compiler = compiler or shader_compiler()
        new = compile_shader(compiler, shader, options.validator)
        if new == old:
            continue
        if options.check:
            stale.append(shader.stem)
        else:
            header.write_text(new)
            print(header.relative_to(ROOT))
    left = set() if options.names else ({header.stem for header in SHADERS.glob("*.h")}
                                        - {shader.stem for shader in shaders})
    stale += sorted(left)
    if stale:
        sys.exit(f"out of date: {', '.join(stale)}; run tools/gpu-shaders.py"
                 + (" and delete headers without a shader" if left else ""))


if __name__ == "__main__":
    main()
