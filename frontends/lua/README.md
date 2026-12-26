# Lua frontend source package

The Lua host frontend builds independently into `libziran-lua.a`. It lexes,
parses, resolves modules and lowers Lua sources and exports the `lua_*` entry
points listed in `package.py`. It depends only on the neutral compiler core,
codegen emitter and runtime headers, never on another frontend. `compile.c` is
an optional source-to-ZX01 service for the compatibility module's loaders;
it is not part of the host archive or the runner.

Use this compiler checkout and its pinned SDK dependencies, with Git, Python
3.12+, Make, a GNU11 C compiler, `ar` and `nm` available:

```sh
make -C frontends/lua SDK=/absolute/path/to/ziran JOBS=1
make -C frontends/lua check SDK=/absolute/path/to/ziran JOBS=1
python3 frontends/lua/package.py --sdk /absolute/path/to/ziran --jobs 1 --committed
```

There is no stable binary ABI for `Frontend`, `Source` or `Node`: build the
archive against the headers used by its consumer. `frontend.mk` records the
actual header dependencies of every unit and rebuilds when those headers
change. The shared [package builder](../../tools/frontend_package.py) checks
the exact export list in `package.py`, records imports and source/header
hashes, checks that editing a shared header invalidates the archive, and
rejects symbol or header dependencies on any frontend not named in `REQUIRES`.

SDK consumers include `frontend.mk`, remove `$(LUA_FRONTEND_SOURCES)` from
their direct compiler units and link `$(LUA_FRONTEND_ARCHIVE)` after their
compiler objects. The production source manifest retains these units for
existing SDK and Windows source builds.

`check` builds the actual archive-linked standalone compiler, headless
saved-image consumer and independent specification validator, then runs the
fixture checks of every frontend package. To check the SDK command driver
separately, optionally comparing image bytes with the standalone images:

```sh
python3 frontends/lua/tests/check.py --sdk /absolute/path/to/ziran \
  --validator /absolute/path/to/compiler/build/zx01-check \
  --standalone /absolute/path/to/compiler/build
```

Archive-only outputs and SDK-driver receipts live in `frontends/lua/build/`.
Temporary object staging lives outside source and is removed after use.

Lua semantics live in the [ziran/lua](https://git.waozi.xyz/ziran/lua)
compatibility package, outside the runtime. The frontend links its C99
functions into the same ZX01 image and emits ordinary calls, arrays, cells
and closures. Tables, metatables, result packs and tail requests are module
data. Running a saved image needs neither Lua sources nor a separate language
engine. A missing compatibility module fails with
`CompatibilityModuleUnavailable: Lua support lives in ziran/lua`.

The fixture `tests/main.lua` covers closures, tables, varargs and string
methods. Its saved-image output is compared with an independent Lua 5.1
executable. Set `LUA_ORACLE` to that executable (default `lua5.1`) when running
the package checks. The runtime-neutral `lua_removal.py` gate additionally
checks native execution and clean missing-module/legacy-native failures.

`runtime-package.json` owns the exact optional compiler source inventory:
the same Lua lexer, parser and lowering, core allocation/string interning,
and shared ZX01 encoder. A module native descriptor selects this package with
`"compilerPackages": ["lua"]`; it cannot supply arbitrary SDK source paths.
The common driver uses this inventory for Linux, Android and web providers.
Static applications that never reach a loader do not link this service.

The `lua.compile` binding accepts source bytes and an optional chunk name.
It returns `[image_bytes, undefined]` or `[undefined, syntax_message]`. It
uses a separate compilation program, never executes the source and never
adds functions to the caller. The verified image exposes its chunk closure
through root entry slot zero and declares its compatibility dependency as
`@external/ziran/lua/lua`, with exports resolved by name by the image loader.
The compatibility module supplies the closure's environment after loading.
`tests/compiler/lua_compiler_package.py` in the SDK checks the compiler's
wire output, caller isolation and syntax errors against a fresh `libzx.a`.

`lua.load` compiles in the same isolated program. On success the provider
relocates the new code using the shared ZX operand helpers and binds the
compatibility module's export vector. Each loaded chunk receives an independent
environment cell. Earlier closures remain callable as the program grows.

The ZXL2 binary format stores lexical tokens with little-endian lengths and
numeric payloads. A function envelope declares its upvalues and returns one
function. The loader checks this shape and instantiates the function directly
without executing the envelope. The ordinary Lua parser and lowering handle
both binary tokens and text. No user-provided ZX instructions are linked.

Proven numeric `+`, `-`, `*`, `/` and unary minus lower to shared arithmetic
operations. Proofs cover numeric literals, parenthesized numeric expressions
and uncaptured numeric-for bindings with numeric bounds and no assignment to
the binding anywhere in the body. Loop bodies that might call user code are
excluded, including indexing, global lookup, metamethod-capable arithmetic
and nested loops. An indirect call could otherwise change a debugger-visible
local. Outside a closed scalar root, ordinary mutable locals and captured cells
do not inherit a proof from their initializers. Dynamic bounds still use the
module's numeric conversion.

A private root with only scalar local computations can also prove numeric
bindings across assignments, branches and loops. With no loops or jumps, each
read uses the assignments preceding it; a branch join keeps Number only when
both paths prove it. A later type change does not invalidate an earlier numeric
operation. Loops and jumps still require every assignment to preserve Number;
failure discards their whole proof. Scalar-only root
results do not retain table interoperability helpers. The SDK's
`tests/compiler/lua_reachability.py` checks returned values in saved and AOT
execution, standalone native behavior and retained helpers for coercion and
table results.

Fixed `_G.name` lookups in a private root select the named global and library
members. Computed keys, aliases and environment reflection retain all families.
Imports, native host entry points, startup configuration, library publication
and returned closures keep the shared environment observable and do not use
this narrowing.
An isolated valid UTF-8 literal print uses the shared print lowering; spelling it
`_G.print` in a private root produces the same image bytes as `print`.
Embedded NULs retain their bytes. Invalid UTF-8 stays on Lua's raw byte path.

Scalar output proofs also cover nested blocks and branches with scalar truth
conditions or proven comparisons. Each branch carries its own local state;
a join keeps a type only when both paths agree, and keeps a formatting constant
only when both values have identical bits, including signed zero. Unknown
numbers still use the Lua number-format module; proven Booleans select their
literal text through ordinary branches. Unproven mixed types retain the general
compatibility path. Numeric comparisons, equality of proven primitives and
`not` produce proven Booleans. Valid UTF-8 strings use the shared text lowering,
including embedded NULs and supplementary characters, without normalization.
The equality proof admits these strings and the single nil representation
produced by the closed root. Invalid UTF-8, byte operations, string ordering
and escaping values retain general Lua semantics.
`and` and `or` retain the selected operand's proof when the left operand's truth
is known, or a shared scalar type when both operands have that type. Their
lowering still selects Lua's actual operand. Proven numbers and strings are
true in conditions, including zero, NaN and empty text; nil is false.
`not` preserves known scalar truth through local bindings and nested negation;
an unknown Boolean remains unknown, including across branches and loop writes.
Numeric for, while and repeat
loops discard incoming constants for every assigned binding, then check that
each normal backedge preserves its incoming scalar type. The for control
binding is a fresh unknown Number on each iteration. Nested loops and prints
inside loops use the same analysis. Calls other than the original `print`,
breaks, jumps, returns and invalid UTF-8 strings exclude this proof.
These proven roots run directly as module initializers, retaining their local
debug records without an unused environment capture or a wrapper closure.
Known string lengths count original Lua bytes, including NUL and multi-byte
UTF-8, through local assignments, concatenation and agreeing branch results.

Proven loop-variable reads explicitly unbox f64 across debugger-visible storage;
the one shared optimizer emits ordinary ZX01 add, sub, mul, fdiv and neg.
The frontend does not fold, reassociate or replace arithmetic identities.
Remainder, power, coercion and unproven operands retain explicit module calls.
Run `python3 tests/zx-image/lua_numeric.py` from the SDK checkout to compare
saved-image and native execution with the recorded LuaJIT reference and inspect
the actual typed instructions and avoided calls. `--refresh` records the same
source with stock LÖVE's LuaJIT; it is an explicit reference update.
