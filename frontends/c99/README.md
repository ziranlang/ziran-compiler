# C99 frontend source package

The C99 host frontend builds independently into `libziran-c99.a`. It
preprocesses, parses, types and lowers C99 translation units and exports the
`c99_*` entry points listed in `package.py`. It depends only on the neutral
compiler core, codegen emitter and runtime headers, never on another frontend.
Guest headers under `include/` are read at compile time from the compiler root;
they are not part of the host archive.

Use this compiler checkout and its pinned SDK dependencies, with Git, Python
3.12+, Make, a GNU11 C compiler, `ar` and `nm` available:

```sh
make -C frontends/c99 SDK=/absolute/path/to/ziran JOBS=1
make -C frontends/c99 check SDK=/absolute/path/to/ziran JOBS=1
python3 frontends/c99/package.py --sdk /absolute/path/to/ziran --jobs 1 --committed
```

There is no stable binary ABI for `Frontend`, `Source` or `Node`: build the
archive against the headers used by its consumer. `frontend.mk` records the
actual header dependencies of every unit and rebuilds when those headers
change. The shared [package builder](../../tools/frontend_package.py) checks
the exact export list in `package.py`, records imports and source/header
hashes, checks that editing a shared header invalidates the archive, and
rejects symbol or header dependencies on any frontend not named in `REQUIRES`.

SDK consumers include `frontend.mk`, remove `$(C99_FRONTEND_SOURCES)` from
their direct compiler units and link `$(C99_FRONTEND_ARCHIVE)` after their
compiler objects. The production source manifest retains these units for
existing SDK and Windows source builds.

`check` builds the actual archive-linked standalone compiler, headless
saved-image consumer and independent specification validator, then runs the
fixture checks of every frontend package. To check the SDK command driver
separately, optionally comparing image bytes with the standalone images:

```sh
python3 frontends/c99/tests/check.py --sdk /absolute/path/to/ziran \
  --validator /absolute/path/to/compiler/build/zx01-check \
  --standalone /absolute/path/to/compiler/build
```

Archive-only outputs and SDK-driver receipts live in `frontends/c99/build/`.
Temporary object staging lives outside source and is removed after use.

The fixture `tests/main.c` covers preprocessing, records, compound literals,
loops, `switch`, string functions and narrowing conversions. Its validated
saved image must print exactly what the host C compiler's native build prints.

`<sys/wait.h>` reuses the guest ID types and decodes Linux wait words, including
those returned by `system()` on Linux. The macros need no host imports. `waitpid()` and
`wait()` use the Linux process service and can collect only children started
through that image's `child: "start"` request. `WNOHANG`, `WUNTRACED` and
`WCONTINUED` are supported. The C spawn header currently builds attributes
and file actions only. `waitid()` is not provided. `tests/sys_wait.c` compares the guest decoding
with the native C library across all 16-bit status words.
