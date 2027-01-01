# Compiling on a GPU

This folder holds the parts of the compiler that can run on a GPU. They use Vulkan 1.3
compute shaders, so AMD, Intel and NVIDIA cards work alike.

- [device.h](device.h) opens a GPU, runs shaders, copies memory and times each stage. It
  loads `libvulkan.so.1` at run time. Building Ziran needs no Vulkan headers:
  [vulkan.h](vulkan.h) declares the few parts it uses.
- [primitives.h](primitives.h) offers prefix sum, compaction and a stable radix sort.
- [build.h](build.h) opens the GPU for `ziran build --gpu` and `ziran cc --gpu`, stops the
  build if it fails and reports its stages. The option is described in the SDK's
  [command line guide](https://git.waozi.xyz/ziran/ziran/src/branch/master/docs/cli.md).
- [c99_tokens.h](c99_tokens.h) splits C into the same tokens as
  [the C reader](../frontends/c99/lexer.c). Sibling C imports and their unconditional
  quoted headers share GPU dispatches and spelling tables. GPU bracket pairs let the
  preprocessor skip nested argument groups and the parser recognize single arguments.
  Macro expansion, type checks and module initialization keep their source order.
  The default minimum is 1 MiB for isolated texts and zero for groups of two or more.
  `ZIRAN_GPU_C99_BYTES` sets the minimum for both, applied to the sum of joined bytes
  in each group. Set it to 0 to include isolated small files too.
- [x86.h](x86.h) writes the x86-64 machine code of a program's functions for
  `ziran build --target native --gpu`, `ziran build app.zx --target aot --gpu -o program.so`
  and `ziran package app.c --gpu -o app`. AOT and packages compile every function, including
  module starts. The CPU still builds the runtime adapter and links the shared library.
  GPU AOT rejects `ZIRAN_ZX01_PROFILE` because the shaders do not use LLVM profile hints.
- [machine/rules_gpu.c](../machine/rules_gpu.c) writes the machine code of
  [`ziran cc --gpu`](../machine/plan.h) with `machine_rules.glsl`. Without `--gpu` the
  processor runs the same file and writes the same bytes. This is the last of many steps, so
  `--gpu` does not make `ziran cc` faster.
- [shaders](shaders/) holds the GLSL sources and what they compile to.

A software device such as Mesa's llvmpipe counts as no GPU unless `ZIRAN_GPU` names it. The
same variable picks one of several GPUs by a part of its name.

## Shaders

Vulkan stores compiled pipelines in `~/.cache/ziran-vulkan` so isolated SDK caches
can share shader preparation. `ZIRAN_GPU_CACHE_HOME` chooses another parent directory.
Entries are private to the user and keyed by device, driver, shader and specialization.

`shaders/NAME.comp` is GLSL 4.60 for Vulkan 1.3 and may include `.glsl` files of that
folder. `shaders/NAME.h` holds the same shader as SPIR-V, the form Vulkan takes. Both are
committed, so building Ziran needs no shader compiler. After changing a shader, run:

```sh
python3 src/compiler/tools/gpu-shaders.py          # compile what changed
python3 src/compiler/tools/gpu-shaders.py --check  # name what is out of date, without a compiler
```

The first run builds [glslang](https://github.com/KhronosGroup/glslang) 16.2.0 at a fixed
commit into `build/tools/glslang` of the SDK, which needs Git, CMake and a C++ compiler. Each header
records a hash of its sources, the compiler's commit and its options. `--check --compile`
compiles everything again and compares the bytes.

A shader has up to 16 storage buffers, in set 0 at bindings 0 and up, and up to 128 bytes
of push constants. The script reads both from the compiled shader. One that uses subgroups
runs in full subgroups of the GPU's usual size: 64 on an AMD RX 570, 32 on an NVIDIA RTX
5060 Ti, 8 on llvmpipe. Do not assume which local index an invocation of a subgroup has, and
never let one workgroup wait for another: Vulkan promises neither.

## Tests

```sh
python3 src/compiler/tests/test_gpu_build.py --compiler PATH     # ziran build --gpu
python3 src/compiler/tests/test_gpu_aot.py                      # Linux packages and AOT
python3 src/compiler/benchmarks/gpu_package.py                 # source to package, 3 pairs
python3 src/compiler/tests/test_gpu_c99_tokens.py                # C tokens, --time for times
python3 src/compiler/tests/test_gpu_x86.py --compiler PATH       # machine code, --random 200
python3 src/compiler/tests/test_gpu_machine.py --compiler PATH   # ziran cc --gpu
python3 src/compiler/tests/test_machine_c.py --gpu               # its rules, random programs
python3 src/compiler/tests/test_gpu_device.py                    # this computer's GPU
python3 src/compiler/tests/test_gpu_device.py --device llvmpipe  # without one
python3 src/compiler/tests/test_gpu_device.py --time             # times of the primitives
```

`test_gpu_device.py` compares the primitives with plain C on edge cases and random input, the
declarations with Vulkan's own header if it is installed, and checks the reasons given
when there is no usable GPU. `test_gpu_build.py` checks that `--gpu` leaves the images as they
are. `test_gpu_x86.py` runs programs interpreted, built with Clang and built on the GPU, and compares what
they do. `test_gpu_c99_tokens.py` compares the tokens of every C file here, edge cases and
random text with those of the C reader, and with `--images --compiler PATH` whole images.
`--sanitize` also finds memory errors and leaks.
