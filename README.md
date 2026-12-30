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

`sdk.lock.json` pins the SDK, its required module repositories, `zx-spec`, and `zx-runtime`.
The spec checkout defaults to `SDK/spec/zx-spec`; use `--spec PATH` to select
another checkout of that same repository. The runtime defaults to `SDK/zx-runtime`;
use `--runtime PATH` for another checkout of that repository. All dependency objects must already
be available locally. Builds export those exact commits into temporary cache
storage and overlay this compiler's sources, replacing the SDK compiler sources.
They never fetch, clone, select older dependencies on failure, or mutate the SDK.
Default builds use working compiler files; `--committed` builds this repository's
HEAD while preserving unrelated active edits; `--revision COMMIT` builds
that compiler commit instead. `--build-dir PATH` selects another output folder. Source staging is deleted after
success or failure. Cache archives remain outside source; final outputs are in
`build/`.

Standalone checks use `CC` (default `cc`) for the register test, ZX01 validator
and C fixtures. Set `FTLC=1` to use `ftlc` on `PATH` for these programs.
`ZIRAN_FTLC=1` selects it when neither `CC` nor `FTLC` is set. The checks never
download FTLC. If FTLC is selected but missing or the host lacks x86-64 Linux
with AVX2 and BMI2, the checks stop. Set `FTLC=0` to use `CC`.
The compiler and runner still use the system toolchain for native objects and libraries.

`check` builds a headless saved-image consumer and the pinned specification's
independent validator. It compiles a TypeScript application, validates and
inspects its emitted ZX01 image, executes that saved image expecting
`compiler-extraction 42`, and checks rejection of truncated bytes. The image,
compiler, runner, validator and JSON verification receipt remain in `build/`.
This verifies image interoperability; it does not claim the runtime is free of
language-policy debt or that frontends, CLI and packaging are already separate
repositories. The [C99](frontends/c99/), [Java](frontends/java/),
[Lua](frontends/lua/), [Python](frontends/python/) and
[TypeScript](frontends/typescript/) source packages each build their host
archive independently from the same shared headers; the standalone compiler
and the SDK link those archives instead of compiling the units directly. Each
package declares its exact exports and the frontend packages it requires, and
the build rejects any other dependency between frontends. Every check compiles
each package's fixture, validates the saved image and compares its output with
the language's reference implementation or recorded output. Lua checks its
named rejection until the `ziran/lua` package restores Lua lowering. Runtime sources come from the pinned
independent `zx-runtime` repository. Platform/HTML sources and compiler cache
tooling remain explicit pinned SDK build dependencies. No release is made by
these commands.

The source hierarchy follows compiler stages:

- [core](core/): source storage, allocation, diagnostics and frontend contracts.
- [frontends](frontends/): [TypeScript](frontends/typescript/), [Java](frontends/java/), [Lua](frontends/lua/), [Python](frontends/python/) and [C99](frontends/c99/).
- [semantics](semantics/): [binding](semantics/binding/), [checking](semantics/checking/) and [types](semantics/types/).
- [codegen](codegen/): lowering, image encoding and [native backends](codegen/native/).
- [driver](driver/): commands, builds, [packages](driver/packages/), [web](driver/web/) and [inspection](driver/inspect/).
- [gpu](gpu/): the parts of a build that can run on a GPU, for `ziran build --gpu`.
- [tools](tools/): standalone build, cache retention and Android crypto tooling.

[tools/sources.list](tools/sources.list) is the ordered production compiler source manifest used by the standalone build and SDK consumers.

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

From the SDK root, `python3 src/compiler/tools/test_compiler_profile.py` checks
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
the default and `1` enable it. Run `python3 src/compiler/tools/test_header_reuse.py` from the
SDK root for macro, include-guard, overlay, content-change and shadowing checks.

C99 macro names use a growing hash index shared by nested expansions. Optional
profiles report `c99.macro.lookups` and bucket-entry `c99.macro.probes`; counters
are inactive during ordinary builds. Run `python3 src/compiler/tools/test_c99_macros.py`
for comparison with native C across growth, colliding names, removal/redefinition,
nested and recursive macros, and preservation of output after a failed build.

C99 scopes with more than eight declarations index ordinary names separately
from their declaration lists. Optional profiles count `c99.names.lookups` and
candidate `c99.names.probes`; ordinary builds do not increment these counters.
Run `python3 src/compiler/tools/test_c99_names.py` for native-oracle checks of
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
