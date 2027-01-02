# Direct Linux Voyager image writer

The test writer lowers all 63 ordered Linux sources to typed IR, packs a ZX01
image, reloads it, and writes it to disk. Each row uses one warm-up and five
fresh processes on Omega. Peak is the median per-process `ru_maxrss`. Each
batch produced identical bytes across all six builds. The independent checker
and native Linux version, help, about, file and export comparisons passed.
The export test compares PNG, PDF and WAV byte for byte.

| Compiler | Elapsed ms | Median ms | Peak KiB | Image bytes | Instructions |
| --- | --- | ---: | ---: | ---: | ---: |
| 2a4783f9 | 948.81, 339.66, 614.38, 637.15, 340.08 | 614.38 | 51,780 | 3,499,464 | 261,296 |
| b06b3801 | 633.65, 273.44, 272.11, 287.06, 282.46 | 282.46 | 34,800 | 2,388,964 | 142,210 |
| 178fe4aa | 296.35, 309.93, 273.22, 278.11, 276.02 | 278.11 | 34,196 | 2,247,316 | 142,210 |
| b4f02667 | 299.56, 273.33, 273.82, 264.55, 272.93 | 273.33 | 34,824 | 2,215,360 | 138,869 |
| 59e4f703 | 269.52, 268.52, 267.43, 278.59, 271.72 | 269.52 | 34,500 | 2,041,884 | 119,142 |
| cce0142b | 252.83, 256.17, 280.34, 249.07, 249.27 | 252.83 | 34,200 | 1,918,308 | 103,588 |

The first batch varied widely with machine load. Treat the byte and instruction
counts as reproducible. The timings include the writer's read-back check and
exclude Make, SDK startup and the separate checker. They cannot establish a
production speedup. The production benchmark lives in the assembly module.

Run from the SDK root with Voyager at `cedf349`, assembly at `754a81c`,
process at `66f8882`, a built runner, process provider and independent checker.

```sh
cc -std=gnu11 -O1 -Isrc src/compiler/tests/asm_ir_image.c src/compiler/codegen/zx01.c modules/asm/ziran_asm.c modules/elf/ziran_elf.c src/zx/context.c build/libzx.a -lm -o build/test-asm-files
python3 -B src/compiler/tests/asm_voyager_image.py build/test-asm-files
```

At `cce0142b` the SHA-256 was `396b8623f35b8ec8c4e4ea48308275f9f044bcb402027b9f7871d3b998d759a8`.
The paired production image had SHA-256 `f209af32580374151128169e90f26693467b4016cd68e3661c0f45341b885dda`.
Seven launches after warm-up with a fresh HOME and XDG_CACHE_HOME each time
gave medians of 11.20 ms direct and 13.78 ms production for `--version`.
For `--headless --text voyager://about` the medians were 74.64 ms direct and
42.27 ms production. This runtime regression remains open.
