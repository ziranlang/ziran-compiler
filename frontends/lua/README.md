# Lua frontend source package

The Lua host frontend builds independently into `libziran-lua.a`. It lexes,
parses, resolves modules and lowers Lua sources and exports the `lua_*` entry
points listed in `package.py`. It depends only on the neutral compiler core,
codegen emitter and runtime headers, never on another frontend. `compile.c` is
the incremental chunk compiler for `load`; it is not part of the host archive
and the standalone check compiles it for syntax only.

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
compatibility package, outside the runtime. Until that package restores Lua
lowering, the frontend rejects every Lua source with the named
`CompatibilityModuleUnavailable` error. The fixture `tests/main.lua` checks that
contract through the standalone compiler and the SDK driver: compilation must
fail by name and write no image. Once lowering is restored, the same fixture
is compared with an external Lua reference implementation.
