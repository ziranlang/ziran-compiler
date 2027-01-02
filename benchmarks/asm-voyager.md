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

## SDK driver on Linux

With compiler `3ac630c7`, set `ZIRAN_NASM_IR=1` for `ziran build` of NASM
sources targeting ZX. This opt-in path links the input files directly into IR.
It reports unsupported inputs without trying the C frontend. The default
remains unchanged while the headless regression and dialect coverage are open.

Run `python3 -B modules/asm/benchmarks/voyager.py` from the SDK root, then
repeat with `ZIRAN_NASM_IR=1`. Each batch runs `make all` once to warm up and
five times to measure, including SDK startup and publication of the typed
image and language bindings. The measured builds used an unchanged compiler
within each batch. The SDK was at `b8ad7d478` with local module changes,
C99 `d861374`, and the same assembly, process and Voyager revisions as above.

| Path | Build ms | Median ms | Peak KiB per build | Image bytes |
| --- | --- | ---: | --- | ---: |
| Default at `d49344a8` | 607, 615, 470, 519, 519 | 519 | 77172, 77948, 78932, 79016, 78420 | 1,979,264 |
| Direct at `3ac630c7` | 300, 306, 303, 295, 297 | 300 | 42656, 42440, 42028, 42860, 41856 | 1,918,304 |

Both images passed the independent revision 2 checker and the five Linux
reference checks. The default digest matched the previous production image.
The direct image had SHA-256 `3805f8df624939bf57b141f8c0fd4bf5406bff072cbc8432f511eaddc13042c0`,
11 functions and 103,586 instructions. It also matched native IndexedDB
persistence and isolated DNS success and NXDOMAIN checks. Seven launches
after warm-up gave medians of 12.15 ms direct and 22.10 ms default for
`--version`, 77.86 ms direct and 53.10 ms default for the headless about page.
Machine load varied across batches. The original 625 ms baseline gives a
62.5 ms target, still well below the current full build time.

### Direct comparison and branch fusion

At `4b766288` the direct path combines a compare or test with its branch
when the branch has no other entry and later instructions do not need the
flags. The same five-build protocol took 291, 282, 287, 290 and 285 ms
(median 287 ms). Peak RSS was 43,920, 44,644, 45,156, 44,912 and 44,176 KiB
(median 44,644 KiB). The preceding liveness change at `e0bfc14b` took
277 ms at the median and left the previous image unchanged.

Fusion reduced the image by 7,004 bytes to 1,911,300 bytes with 11 functions
and 106,091 instructions. SHA-256 was
`b29f5ddc50fa5ec7ef758738e9eec732ad8b73e3bd0f51f6b403515cdb098145`.
The independent checker and five Linux reference cases passed. Seven launches
after warm-up gave medians of 13.18 ms for version and 69.83 ms for the
headless about page. The about page is still slower than the default path.

### Shared verifier and NASM includes

At compiler `62ad9b90` and assembly `a1c06882`, the NASM unit benchmark
alternated the previous and current modules in the same process. Across 13
pairs after warm-up, the median fell from 174.54 to 167.54 ms. All 13 pairs
favored sharing normalized headers. Both produced 271,364 steps and 110
sections. Includes were read on every request and expanded with each unit's
own definitions. No state survived a link.

| Path | Build ms | Median ms | Peak KiB per build | Image bytes |
| --- | --- | ---: | --- | ---: |
| Default | 415, 398, 405, 386, 395 | 398 | 78648, 79352, 79284, 78988, 78852 | 1,979,264 |
| Direct | 281, 277, 283, 285, 269 | 281 | 40544, 40188, 40512, 40044, 41304 | 1,911,300 |

Both image digests stayed unchanged and passed the checker and all five
reference cases. Direct launch medians were 11.88 ms for version and 69.10 ms
for the about page. Full build medians just before this change were 387 ms
and 277 ms respectively, so the isolated improvement was too small to
establish an end-to-end gain across those batches.

### Compact optimizer index and byte rows

`b6a06a3c` reduced each indexed operation from 40 to 24 bytes on 64-bit
hosts. Its five-build median was 270 ms direct with 41,912 KiB peak RSS.
The complete process peak still varies between runs. Assembly `dc50a5df`
then removed formatting and reparsing for byte rows. Alternating the two
assembly builds for 13 pairs after warm-up reduced the median for the
ordered unit alone from 169.11 to 157.53 ms, with all pairs faster. NASM
section comparisons matched on 75 of 75 Voyager sources.

Compiler `224a01c7` pins both changes. Both paths retained their previous
image hashes and passed the independent reader and five Linux reference
checks. The launch columns give medians of seven launches after warm-up.

| Path | Build ms | Median ms | Peak KiB per build | Version ms | About ms |
| --- | --- | ---: | --- | ---: | ---: |
| Default | 366, 375, 371, 380, 375 | 375 | 80824, 80812, 80680, 81476, 81996 | 14.69 | 45.09 |
| Direct | 257, 253, 255, 254, 252 | 254 | 42852, 43040, 43408, 43232, 43544 | 11.31 | 68.37 |

The direct path is 2.46 times as fast as the original 625 ms baseline and
1.48 times as fast as the current default for this build. Its median peak
was 43,232 KiB. Keep it opt-in while the headless about page is slower.

### Compact dispatch and NASM global lookup

Compiler `226a5035` separates short and extended tags, combines a direct
call's continuation push and jump, and branches directly from the stack
check to the return-token handler. This reduced the direct image from
1,911,300 to 1,897,040 bytes. Assembly `d0d472f` indexes global symbols
across input files and preserved the new image byte for byte. Its median
ordered NASM unit time fell from 157.11 to 154.68 ms in 13 alternating
pairs after warm-up, with all pairs faster.

| Direct path | Build ms | Peak KiB per build | Version ms | About ms |
| --- | --- | --- | ---: | ---: |
| Compact dispatch | 277, 263, 247, 248, 255 | 42428, 41856, 42304, 43468, 43532 | 12.02 | 63.49 |
| With global index | 271, 256, 246, 252, 252 | 43392, 43412, 43192, 43192, 43540 | 11.26 | 62.79 |

The latest median is 252 ms with 43,392 KiB peak RSS, or 2.48 times the
original build speed. The 62.5 ms build target remains open. Seven-launch
about medians also reached 66.11 ms on the same image. Keep direct IR
opt-in pending runtime parity. The independent reader counted 106,082
instructions in 11 functions. All five Linux references passed. The
image SHA-256 is `0e87751bce642c9a3431573dcdb14bf7bd523788b6e83647b94e36efa14e4082`.

### Reusing template keys and classifying scalar instructions early

Compiler `e12373a3` reuses the normalized first step of each compact
shape. In 13 alternating direct writer pairs with equal image hashes,
median time fell from 208.19 to 204.23 ms, with 12 faster pairs. Assembly
`54b035c` routes scalar instructions using the native encoder's mnemonic
classification. In a separate 13-pair test of just the NASM unit, median
time fell from 161.26 to 152.21 ms, with all pairs faster.

| Direct path | Build ms | Peak KiB per build |
| --- | --- | --- |
| Reused keys | 250, 246, 249, 257, 246 | 38680, 39252, 38416, 38848, 38280 |
| With scalar classification | 237, 237, 240, 237, 237 | 39892, 40104, 39124, 39744, 39192 |

Both full builds produced the same 1,897,040-byte image as the preceding
measurement and passed the independent reader and all five Linux references.
At 237 ms and 39,744 KiB median peak, compilation was 2.64 times as fast
as the original build. Seven launches after warm-up measured 11.83 ms for
version and 62.40 ms for about. The full-build target remains 62.5 ms.

### Shared register builder and NASM line normalization

Compiler `8baacfca` with assembly `c3ad6da` uses the same typed builder
for scalar and general register import, initializers and direct emission.
The serializer accepts read-only IR. Two alternating runs of 13 pairs on
the ordered NASM unit measured 163.03 to 152.31 ms (9 faster) and 152.58
to 146.61 ms (10 faster) after skipping runs of padding and comment tails.
The following medians cover all 63 inputs and the complete build.

| Path | Build ms | Peak KiB | Image bytes |
| --- | ---: | ---: | ---: |
| Original baseline | 625 | 79792 | 1976920 |
| Default via C | 377 | 76216 | 1979264 |
| Direct IR | 232 | 38480 | 1897040 |

Both image hashes stayed unchanged from the previous revision. The independent
reader and five Linux reference checks passed for both. Direct version and
about took 11.56 and 61.80 ms over seven measured launches after warm-up.
Direct compilation reached 2.69 times baseline throughput with 51.8% less
peak memory. The goal is 62.5 ms per complete build.

### Integer encoder dispatch

With assembly `7917e90` the encoder borrows the parser's operand array,
restricts the MVEX lookup and dispatches common scalar operations earlier.
Across 13 alternating pairs the ordered NASM unit median fell from 148.16
to 135.54 ms with 12 faster pairs. The four unit counts stayed equal.

| Path | Build ms | Median peak KiB | Version ms | About ms |
| --- | ---: | ---: | ---: | ---: |
| Default via C | 352 | 81408 | 15.60 | 44.41 |
| Direct IR | 226 | 43028 | 11.00 | 62.27 |

Direct full builds took 226, 220, 221, 233 and 247 ms. The two images
retained their respective hashes and passed the independent reader and
five Linux reference checks. Direct compilation reached 2.77 times the
original baseline. About remains slower on the direct image.

### Absolute symbol probes

Assembly `abb4233` filters NASM identifiers by first byte and length before
looking up absolute constants. In 13 alternating pairs the ordered unit
median went from 130.42 to 127.57 ms with 10 faster pairs and identical
unit counts. Whole builds had more variation than the isolated improvement.

| Path | Five builds in ms | Median ms | Median peak KiB | Version ms | About ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Default via C | 337, 338, 337, 352, 360 | 338 | 81288 | 15.52 | 45.83 |
| Direct IR | 224, 250, 234, 264, 238 | 238 | 43480 | 11.67 | 62.13 |

The two images retained their respective hashes and passed the independent
reader and five Linux reference checks. Direct builds reached 2.63 times
the original throughput. The about workload still favors the default path.

### Repeated scalar instructions

Assembly `59daefb` reuses fully matched scalar instruction text after
constant folding within a single ordered link. The 13 alternating NASM
pairs all improved, from 128.00 to 103.16 ms median. Step and section
counts, initialized bytes and zero-fill totals matched.

Five direct builds took 185, 199, 191, 190 and 194 ms after warm-up.
Median peak was 40796 KiB. The median of 191 ms is 3.27 times the original
throughput. The 1897040-byte image retained its hash and passed the
independent reader and all five Linux references. Seven warm launches
measured 12.95 ms for version and 64.37 ms for headless about. The cache
is released before IR construction and never persists across builds.

With `ZIRAN_COMPILER_PROFILE=1`, the default Voyager build generated
3664497 bytes of C, lexed 183562 tokens in one lexer invocation, parsed
one C module and reconstructed 179 functions from registers. With
`ZIRAN_ASM_IR=1` all five counts were zero and all 11 functions entered
the encoder as typed bodies. Both image hashes matched the unprofiled runs.

### NASM directive recognition

Assembly `140ca1d` uses ASCII case folding for directive names. All 13
alternating ordered-unit pairs improved. The median fell from 101.65 to
96.61 ms with identical step, section, initialized byte and zero-fill counts.

| Path | Five builds in ms | Median ms | Median peak KiB | Version ms | About ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Default via C | 364, 368, 355, 392, 373 | 368 | 76516 | 15.63 | 46.63 |
| Direct IR | 188, 181, 180, 188, 185 | 185 | 38832 | 12.10 | 61.99 |

Each path retained its image hash and passed the structural reader and
five native comparisons. At 185 ms, direct compilation is 3.38 times as
fast as the original 625 ms baseline. Headless about still takes 33%
longer on the direct image than on the current default image.

### Compact liveness and source scanning

Compiler `e23057ac` tracks only the arithmetic predicates and syscall
flags register during compact liveness. Two alternating 13-pair writer
runs measured 140.88 to 139.13 ms and 152.13 to 150.02 ms with identical
bytes. Assembly `d99899f` scans runs of ordinary ASCII during normalization.
In 27 alternating pairs, the ordered unit improved from 95.65 to 94.46 ms
with 22 faster pairs. These isolated gains are smaller than the variation
between whole-build sessions.

Five direct builds took 173, 171, 168, 169 and 170 ms, median 170 ms and
39460 KiB. The same 1897040-byte image passed the structural reader and
all five Linux comparisons. Seven warm launches gave 13.28 ms for version
and 68.47 ms for headless about. The identical image hash rules out a
change in generated instructions as the cause of the launch time variation.

Assembly `b1333ae` uses the expanded line boundary to skip repeated label
scans and tests quote characters directly during constant folding. The
63-source ordered unit took 95.90 ms before and 92.57 ms after across 27
alternating pairs, with 24 faster pairs. Both produced 271364 steps and
110 sections. Fixed references to text literals above 2 GiB also preserve
the full guest address in both layouts.

Five full direct builds took 172, 174, 172, 176 and 167 ms. Median peak
RSS was 42280 KiB and the largest peak was 42856 KiB. The unchanged
1897040-byte image passed the structural reader and all five Linux
comparisons. Seven warm launches gave medians of 12.34 ms for version
and 61.55 ms for headless about.

Compiler `4e5f1d1e` reuses each reverse branch link for its destination
after liveness analysis. In 27 alternating writer pairs, median peak RSS
fell from 34376 to 33060 KiB (25 pairs lower). Median times were 135.87
and 134.13 ms. Assembly `db44c4f` releases symbols, relocations and encoded
text before the direct IR callback. In a second 27-pair comparison, peak
RSS fell from 33296 to 28380 KiB (all pairs lower). Times were 141.97 and
141.88 ms. The standalone writer produced the same bytes in every run.

Full direct builds took 170, 169, 187, 175 and 169 ms with median peak RSS
37204 KiB and maximum 37432 KiB. The 1897040-byte image was unchanged and
passed the structural reader and all five Linux comparisons. Seven warm
launches gave 11.85 ms for version and 63.38 ms for headless about.

Assembly `0cb295b` lends spare instruction capacity to the ordered NASM
consumer. Expanding calls backwards reduced writer peak RSS in all 27
alternating pairs, from a median 28176 to 25748 KiB. The writer took
141.13 and 139.10 ms respectively, with only 15 faster pairs. Both
produced identical bytes. Full direct builds took 180, 181, 185, 193 and
181 ms, median peak RSS 35896 KiB and maximum 36424 KiB. These results
support a memory improvement. Timing varies across sessions. The same
1897040-byte application passed the independent reader and all five Linux
comparisons. Seven warm launches gave medians of 12.07 ms for version
and 65.81 ms for headless about.
