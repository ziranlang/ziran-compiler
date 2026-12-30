#!/usr/bin/env python3
"""Check gpu/: its Vulkan declarations, shaders, refusals and primitives.

    python3 src/compiler/tools/test_gpu_device.py                    # the GPU of this computer
    python3 src/compiler/tools/test_gpu_device.py --device llvmpipe  # Mesa's software device
    python3 src/compiler/tools/test_gpu_device.py --time             # times of the primitives

It needs a GPU, or --device to name a software one.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
GPU = ROOT / "gpu"
# Not FTLC, whose programs cannot load a library such as Vulkan's.
CC = shlex.split(os.environ.get("CC", "cc"))
SHADERS = ["scan_blocks", "scan", "compact", "sort_count", "sort_move"]


def build(sources, output):
    subprocess.run([*CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", *map(str, sources),
                    "-o", str(output)], check=True)


def layout_program(system):
    """Print every size, offset and number that gpu/vulkan.h declares."""
    text = re.sub(r"/\*.*?\*/", "", (GPU / "vulkan.h").read_text(), flags=re.DOTALL)
    lines = []
    for body, name in re.findall(r"typedef struct \{(.*?)\} (Vk\w+);", text, re.DOTALL):
        lines.append(f'printf("{name} %zu\\n", sizeof({name}));')
        for statement in body.split(";"):
            for part in statement.split(","):
                field = re.search(r"(\w+)\s*(?:\[\d+\]\s*)*$", part.strip())
                # Names with an underscore are groups of fields that gpu/ never reads.
                if field and "_" not in field.group(1):
                    path = f"{name}, {field.group(1)}"
                    lines.append(f'printf("{path} %zu %zu\\n", offsetof({path}), '
                                 f"sizeof((({name} *)0)->{field.group(1)}));")
    for name in sorted(set(re.findall(r"^\s*(?:#define )?(VK_[A-Z0-9_]+)\s*(?:=|\S)", text, re.MULTILINE))):
        lines.append(f'printf("{name} %llx\\n", (unsigned long long)(int64_t)({name}));')
    header = "<vulkan/vulkan_core.h>" if system else f'"{GPU / "vulkan.h"}"'
    version = ("#undef VK_VERSION_1_3\n#define VK_VERSION_1_3 VK_API_VERSION_1_3\n" if system else "")
    return (f"#include {header}\n#include <stddef.h>\n#include <stdint.h>\n#include <stdio.h>\n{version}"
            "int main(void) {\n  " + "\n  ".join(lines) + "\n  return 0;\n}\n"), len(lines)


def check_layout(folder):
    found = subprocess.run([*CC, "-E", "-x", "c", "-"], input="#include <vulkan/vulkan_core.h>\n",
                           text=True, capture_output=True)
    if found.returncode:
        print("not checked: gpu/vulkan.h, because <vulkan/vulkan_core.h> is not installed")
        return
    outputs = []
    for system in (False, True):
        text, count = layout_program(system)
        source = folder / f"layout-{int(system)}.c"
        source.write_text(text)
        build([source], source.with_suffix(""))
        outputs.append(subprocess.check_output([source.with_suffix("")], text=True).splitlines())
    different = [pair for pair in zip(*outputs) if pair[0] != pair[1]]
    if different or len(outputs[0]) != len(outputs[1]):
        sys.exit("gpu/vulkan.h differs from Vulkan's header:\n" +
                 "\n".join(f"  {ours}  (Vulkan: {theirs})" for ours, theirs in different))
    print(f"gpu/vulkan.h: {count} sizes, offsets and numbers match Vulkan's header")


def refusal(program, folder, **settings):
    """Return why the program finds no GPU under these settings."""
    env = {key: value for key, value in os.environ.items() if key != "ZIRAN_GPU"}
    done = subprocess.run([program], env=dict(env, **settings), capture_output=True, text=True, cwd=folder)
    if done.returncode != 2:
        sys.exit(f"expected a refusal under {settings}, got {done.returncode}:\n{done.stdout}{done.stderr}")
    return done.stdout.strip()


def check_refusals(program, folder):
    reason = refusal(program, folder, ZIRAN_GPU="no such device")
    assert "no such device" in reason, reason
    print(f"refused: {reason}")
    reason = refusal(program, folder, VK_DRIVER_FILES=str(folder / "missing.json"))
    assert "driver" in reason or "no GPU" in reason, reason
    print(f"refused: {reason}")
    software = [path for place in ("/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d")
                for path in Path(place).glob("lvp_icd*.json")]
    if software:
        reason = refusal(program, folder, VK_DRIVER_FILES=str(software[0]))
        assert "runs on the processor" in reason, reason
        print(f"refused: {reason}")
    else:
        print("not checked: refusing a software device, because Mesa's is not installed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--device", action="append", help="part of a GPU's name; may be repeated")
    parser.add_argument("--time", action="store_true", help="time the primitives instead")
    parser.add_argument("--items", type=int, help="items of the largest case")
    options = parser.parse_args()
    items = ["--items", str(options.items)] if options.items else []
    subprocess.run([sys.executable, ROOT / "tools/gpu-shaders.py", "--check", *SHADERS], check=True)
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        program = folder / "primitives"
        build([GPU / "tests/primitives.c", GPU / "primitives.c", GPU / "device.c"], program)
        if not options.time:
            check_layout(folder)
            check_refusals(program, folder)
        for device in options.device or [None]:
            env = dict(os.environ, ZIRAN_GPU=device) if device else dict(os.environ)
            done = subprocess.run([program, *items, *(["--time"] if options.time else [])], env=env)
            if done.returncode:
                sys.exit(f"failed on {device or 'the default GPU'}")


if __name__ == "__main__":
    main()
