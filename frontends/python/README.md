# Python frontend source package

The Python host frontend builds independently into `libziran-python.a` and
exports `python_parse`, the parser session and script-cache entry points listed
in `package.py`. Syntax comes from `python3 -I -S` on `PATH` at compile time,
through a cached grammar session. The frontend lowers that syntax to generated
TypeScript source and parses it with the [TypeScript package](../typescript/),
which `REQUIRES` declares. Compatibility behavior lives in the generated
intrinsics, not in the runtime.

Use this compiler checkout and its pinned SDK dependencies, with Git, Python
3.12+, Make, a GNU11 C compiler, `ar` and `nm` available:

```sh
make -C frontends/python SDK=/absolute/path/to/ziran JOBS=1
make -C frontends/python check SDK=/absolute/path/to/ziran JOBS=1
python3 frontends/python/package.py --sdk /absolute/path/to/ziran --jobs 1 --committed
```

There is no stable binary ABI for `Frontend`, `Source` or `Node`: build the
archive against the headers used by its consumer. `frontend.mk` records the
actual header dependencies of every unit and rebuilds when those headers
change. The shared [package builder](../../tools/frontend_package.py) checks
the exact export list in `package.py`, records imports and source/header
hashes, checks that editing a shared header invalidates the archive, and
rejects symbol or header dependencies on any frontend not named in `REQUIRES`.

SDK consumers include `frontend.mk`, remove `$(PYTHON_FRONTEND_SOURCES)` from
their direct compiler units and link `$(PYTHON_FRONTEND_ARCHIVE)` after their
compiler objects, before the TypeScript archive. The production source manifest
retains these units for existing SDK and Windows source builds.

`check` builds the actual archive-linked standalone compiler, headless
saved-image consumer and independent specification validator, then runs the
fixture checks of every frontend package. To check the SDK command driver
separately, optionally comparing image bytes with the standalone images:

```sh
python3 frontends/python/tests/check.py --sdk /absolute/path/to/ziran \
  --validator /absolute/path/to/compiler/build/zx01-check \
  --standalone /absolute/path/to/compiler/build
```

Archive-only outputs and SDK-driver receipts live in `frontends/python/build/`.
Temporary object staging lives outside source and is removed after use.

The fixture `tests/main.py` covers classes, closures, comprehensions, keyword
arguments, f-strings and container formatting. Its validated saved image must
print exactly what CPython prints for the same file.
