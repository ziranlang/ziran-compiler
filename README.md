# Ziran compiler

This is the compiler extracted from `ziran/ziran:src/compiler`, preserving
945 source-history commits, authors, dates and messages. The extraction tip is
`334d90b06de55482aa9eaad26c205fd8400054e5`; its tree is exactly the SDK subtree
at `6796d423ca10232585ce8df62dbaafc870b80c7f`. The subsequent compiler change
from SDK `0458c60ad7b1c9718bc866af45d09b5e153b3e58` is preserved as
`19bfe81563f3ee447780d299ffddbef4a58a430e`.

The canonical checkout lives at the SDK's `src/compiler`. It also builds
independently: its own source list and build entry point never invoke the SDK
Makefile or use an existing SDK compiler/runner. C99-compatible compiler sources
currently require the SDK's GNU11 build dialect. Python 3.12+, Git, a C compiler,
`ar` and Make are required. Display libraries and Node are not required.

```sh
make SDK=/absolute/path/to/ziran JOBS=2
make check SDK=/absolute/path/to/ziran JOBS=2
python3 tools/standalone.py --sdk /absolute/path/to/ziran --jobs 2 --check --committed
```

`sdk.lock.json` pins the SDK, its required module repositories, `zx-spec`, `zx-runtime` and `zx-runner`.
The SDK revision supplies the exact `src/platform` and `src/ui` gitlinks.
The spec checkout defaults to `SDK/spec/zx-spec`; use `--spec PATH` to select
another checkout of that same repository. The runner lives at `SDK/zx-runner`. The runtime defaults to `SDK/zx-runtime`;
use `--runtime PATH` for another checkout of that repository. All dependency objects must already
be available locally. Builds export those exact commits into `build/standalone`
and overlay this compiler's sources, replacing the SDK compiler sources.
They never fetch, clone, select older dependencies on failure, or mutate the SDK.
Default builds use working compiler files; `--committed` builds this repository's
HEAD while preserving unrelated active edits; `--revision COMMIT` builds
that compiler commit instead. `--build-dir PATH` selects another output folder. Source staging is deleted after
success or failure. Cache archives remain outside source; final outputs are in
`build/`.

Standalone checks use `CC` (default `cc`) for the register test, ZX01 validator
and C fixtures.
The compiler and runner still use the system toolchain for native objects and libraries.

`check` builds a headless saved-image consumer and the pinned specification's
independent validator. It compiles a TypeScript application, validates and
inspects its emitted ZX01 image, executes that saved image expecting
`compiler-extraction 42`, and checks rejection of truncated bytes. The image,
compiler, runner, validator and JSON verification receipt remain in `build/`.
## Language repositories

The compiler pins eight independent repositories at `frontends/<name>`.
Each contains its own source history, license, tests, Makefile and `package.py`.
The compiler revision selects the matching versions of all eight. Provision the
nested repositories recursively when setting up the SDK. Commit frontend changes
in their own repository first, then advance the compiler pin and the SDK pin.

Run `make -C frontends/c99 check SDK=/absolute/path/to/ziran` to check only C99
fixtures. `--check --frontend NAME` stages the selected packages and follows
`REQUIRES` for the compiler that runs the fixtures. When SDK records are needed,
a separate producer in the same staging directory builds them from C sources
and the shared TypeScript probe. The receipt lists producer-only readers under
`record_producer_only`. They are excluded from the selected compiler.
`frontend_modules` in `sdk.lock.json` lists the SDK modules that only specific
frontends use. The standalone runner includes the Lua compiler provider only
when the selection includes Lua.

`make check SDK=...` selects changed frontend repositories from the
working tree or the latest commit. Set `BASE` to compare a longer range. JVM
changes select Java and Kotlin. Shared compiler changes run the full suite,
which can also be requested with `make check-all SDK=...`.

From the SDK, `npm run check -- --frontend c99` checks the saved images, portable
compiler and the C99 regressions listed in `frontends/c99/tests/sdk/suite.txt`.
`npm run check -- --base REV` compares SDK pins across a push. Use `--list` to
inspect selection, or `npm run check:all` for the complete SDK suite. Tests
specific to one language live under its `tests/` directory. Cross-language
comparisons remain in the SDK.

Each package declares a core interface version, host units and exports.
`REQUIRES` lists the other frontend archives it uses. `PORTABLE_REQUIRES`
lists the frontends its portable compiler needs, including readers for library
sources. The bootstrap follows those dependencies starting at the requested
packages. A build without C99 prepares the required precompiled library records.
`USES_TREE` selects checking and lowering independently of the TypeScript
parser. `USES_JVM` selects shared Java and Kotlin support. `SOURCE_ENDINGS`
and `DISPLAY_NAME` drive both the compiler registry and the portable launcher.
The first ending can accept additional files when `MULTI_FILE` is true.
Run `python3 -B tools/language_registry.py --write` after changing recognition
rules and commit both generated tables. This lets a partial checkout diagnose
an omitted language without reading its package at build time.

The SDK and standalone compiler link the resulting archives. The
standalone checks validate symbol and header boundaries, compile fixtures and
compare saved-image execution with the expected output. A committed build reads
each frontend from the commit recorded by the compiler, even when its checkout
has moved ahead.

From the compiler root, build a single host archive with
`make -C frontends/go SDK=/absolute/path/to/ziran`. From the SDK root, use
`python3 src/compiler/tools/bootstrap.py --languages go -o build/compiler-go.zx`
to build a portable compiler with the dependencies required by Go. Use
`--sources` to inspect that selection. Run
`build/ziran-compile run build/compiler-go.zx -- --version` to see the SDK version
and sorted list of included languages. Launchers pass `--sdk-version VERSION`
after the source path to reject incompatible compilers before reading the source
or writing output. Native archives and portable compiler
images have different dependencies. A portable compiler may also compile C
library sources or use another package to parse generated code.

The source hierarchy follows compiler stages:

- [core](core/): source storage, allocation, diagnostics and frontend contracts.
- [frontends](frontends/): [C99](https://git.waozi.xyz/ziran/ziran-compiler-c99), [Go](https://git.waozi.xyz/ziran/ziran-compiler-go), [Java](https://git.waozi.xyz/ziran/ziran-compiler-java), [Kotlin](https://git.waozi.xyz/ziran/ziran-compiler-kotlin), [Lua](https://git.waozi.xyz/ziran/ziran-compiler-lua), [Pascal Script](https://git.waozi.xyz/ziran/ziran-compiler-pascalscript), [Python](https://git.waozi.xyz/ziran/ziran-compiler-python), [TypeScript and JavaScript](https://git.waozi.xyz/ziran/ziran-compiler-typescript).
- [semantics](semantics/): [binding](semantics/binding/), [checking](semantics/checking/) and [types](semantics/types/).
- [codegen](codegen/): lowering, image encoding and [native backends](codegen/native/).
- [driver](driver/): commands, builds, [packages](driver/packages/), [web](driver/web/) and [inspection](driver/inspect/).
- [gpu](gpu/): the parts of a build that can run on a GPU, for `ziran build --gpu`.
- [tests](tests/): compiler checks. Run `python3 -B -m unittest discover -s tests` for the selection unit tests.
- [tools](tools/): standalone build and Android crypto tooling.

[tools/sources.list](tools/sources.list) is the ordered production compiler source manifest used by the standalone build and SDK consumers.

## Direct assembly builds

Set `ZIRAN_ASM_IR=1` for an opt-in native SDK `ziran build` targeting `zx`
or `zx01`. GNU x86-64 `.s` files, Intel `.asm` files and ordered NASM inputs
use the typed IR builder directly. NASM declarations and includes keep their
per-file scope. The older `ZIRAN_NASM_IR=1` switch applies only to `.asm`
when `ZIRAN_ASM_IR` is unset. A rejected direct input stops the build.
ARM32 and AArch64 still require the default compiler path.

`python3 -B src/compiler/tests/asm_driver.py` from the SDK root checks the
selected compiler phase, saved image execution, exit status and diagnostics.
See [Voyager measurements](benchmarks/asm-voyager.md) for the full build.

## Compilation profiling

Set `ZIRAN_COMPILER_PROFILE=1` when invoking a compiler command such as `build`
or `check`. At process exit, the compiler writes one JSON object to stderr;
stdout and the emitted image are unchanged. Unset the variable for scored
latency measurements. Disabled profiling reads no clocks and allocates no records.

The versioned `compiler_profile` report contains monotonic `elapsed_ns`,
`unscoped_ns` and per-phase/module records with `calls`, `inclusive_ns`,
`self_ns` and `count`. Inclusive time includes measured children, including
recursive imports; self time excludes them. Sum self times, not inclusive
times. Counters include lexed/preprocessed tokens, C99 module parses, source
attempts, function/module counts before and after linking and encoded bytes.
`incomplete` and `abandoned_scopes` flag errors or speculative diagnostic
unwinding; do not score such reports as complete profiles. Exit-time reports
are unavailable when `run` replaces the compiler with another process.

From the SDK root, `python3 src/compiler/tests/test_compiler_profile.py` checks
image equivalence, quiet operation, nested accounting and diagnostic unwinding
against the current `build/ziran-compile`.

C99 includes share immutable raw lexer tokens within one frontend compilation.
Every include still resolves and reads the actual file before matching its path
and bytes. A complete `#ifndef NAME` / `#define NAME` envelope can skip its
body while the current macro table defines NAME. Outer else/elif branches and
content after the guard retain the directive walk. Undefining a guard allows
re-entry; overlays and newly shadowing headers remain live. This saves repeated header
lexing across modules; it is not a persistent preprocessed or module cache.
Profiles count `c99.header.lex.hits`, `misses`, `bytes_read` (misses only) and
`bytes_reused`; guard skips count `c99.header.guard.hits` and `tokens_skipped`.
`ZIRAN_C99_HEADER_GUARDS=0` disables the skip for differential measurements;
the default and `1` enable it. Run `python3 src/compiler/frontends/c99/tests/sdk/test_header_reuse.py` from the
SDK root for macro, include-guard, overlay, content-change and shadowing checks.

C99 macro names use a growing hash index shared by nested expansions. Optional
profiles report `c99.macro.lookups` and bucket-entry `c99.macro.probes`; counters
are inactive during ordinary builds. Run `python3 src/compiler/frontends/c99/tests/sdk/test_c99_macros.py`
for comparison with native C across growth, colliding names, removal/redefinition,
nested and recursive macros, and preservation of output after a failed build.

C99 scopes with more than eight declarations index ordinary names separately
from their declaration lists. Optional profiles count `c99.names.lookups` and
candidate `c99.names.probes`; ordinary builds do not increment these counters.
Run `python3 src/compiler/frontends/c99/tests/sdk/test_c99_names.py` for native-oracle checks of
growth, collisions, typedef shadowing, parameter order and diagnostics.

## Faults of other compilers

This code avoids two faults of the compilers that build it or its output.

Clang up to 21 makes an endless loop of `for (double i = 0; i <= 2147483647; i++)`. It
counts in 32 bits instead of with doubles and forgets the number after the last one;
`i >= -2147483648` has the same fault when counting down. It also finds the end by
itself, as in `i <= size - 1`. `codegen/native/counted_ends.h` puts a fence into such
comparisons. LLVM's main branch counts that number too (`tryConvertToIntegerIV`).
Test: `tests/zx-image/counted_ends.py`.

GCC 14.2 takes the wrong side of `(bits >> x) & 1 ? x : 8` for x86-64 at `-O2`, when one
of the two results is the number of the bit. It makes that of `x == 7 || x == 1 ? x : 8`
as well, if it knows that `x` is small. `codegen/value_flow.h` uses a `switch` there. The
fault is GCC's PR118623, repaired in 14.3.
