# C99 frontend source package

The C99 host frontend builds independently into `libziran-c99.a`. It
preprocesses, parses, types and lowers C99 translation units and exports the
`c99_*` entry points listed in `package.py`. It depends only on the neutral
compiler core, codegen emitter and runtime headers, never on another frontend.
Guest headers under `include/` are read at compile time from the compiler root;
they are not part of the host archive.

`int main(int argc, char **argv)` receives the process service's argument words,
including the program name and any empty arguments. The vector ends with a null
pointer. Strings are writable UTF-8 and remain valid through exit handlers.
`getprogname()` starts with the basename of the first word. `main(void)` does
not request arguments. Use `./ziran run program.zx -- arg1 arg2` in the SDK.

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
  --validator /absolute/path/to/ziran/spec/zx-spec/build/zx01-check \
  --standalone /absolute/path/to/compiler/build
```

Archive-only outputs and SDK-driver receipts live in `frontends/c99/build/`.
Temporary object staging lives outside source and is removed after use.

The fixture `tests/main.c` covers preprocessing, records, compound literals,
loops, `switch`, string functions and narrowing conversions. Its validated
saved image must print exactly what the host C compiler's native build prints.

`<endian.h>` converts 16-, 32- and 64-bit values between the little-endian
ZX memory representation and either byte order. `F_GETPIPE_SZ` and
`F_SETPIPE_SZ` query and resize the shared buffer for a pipe or FIFO. ZX
rounds capacity to a power of two from 4 KiB to 1 MiB. Resizing preserves
queued bytes and file spans. Shrinking below the queued byte count fails
with `EBUSY`.

`<sys/wait.h>` reuses the guest ID types and decodes Linux wait words, including
those returned by `system()` on Linux. The macros need no host imports. `waitpid()` and
`wait()` use the Linux process service and can collect only children started
through that image's process service. `WNOHANG`, `WUNTRACED` and
`WCONTINUED` are supported. `waitid()` is not provided.
`tests/sys_wait.c` compares the guest decoding
with the native C library across all 16-bit status words.

`<spawn.h>` runs `posix_spawn` and `posix_spawnp` through the Linux process
service. `posix_spawnp` searches the image's `PATH`. Pass an explicit path
when `PATH` is unset. Child file actions run in order and use host paths.
Use `ziran_process_realpath(path)` from `<ziran_process.h>` to resolve a UTF-8
host path via the process module's existing file service before spawning.
Relative paths use the host working directory. Free the returned string with
`free()` or inspect `errno` on failure. Ordinary `realpath` only sees files in
the image. `tests/process_path.c` compares host paths and errors with libc.

`ziran_process_read_file(path, &data, &length)` uses the same process service
on command-line hosts. It follows symlinks and reads through EOF, including
from `/dev/stdin`. On success it returns 0 and sets `data` to a caller-owned
`unsigned char *`. Use the `size_t` length for binary data and `free(data)`
even for an empty file. On failure it returns -1 and sets `errno`. Ordinary
`open()` stays in the image filesystem. Run `python3 tests/process_read.py`
to check a saved image against binary files and piped input.

The child can inherit standard streams, `/dev/null` and anonymous pipes.
Passing an image-only file, FIFO, socket or terminal returns `ENOTSUP`.
An exported pipe uses the host for subsequent reads, writes and closes.
`tests/spawn_child.c` checks bidirectional I/O, attributes, descriptor actions,
working-directory changes, path search, errors and reaping.

On Linux, `<sys/syscall.h>` accepts `syscall(SYS_pidfd_open, pid, flags)`
for a child still owned by this image's process service. Flags may be zero
or `O_NONBLOCK` where the kernel supports it. Other syscall numbers fail
with `ENOSYS`. The close-on-exec guest descriptor can be duplicated and
polled alongside exported pipes and local descriptors. Polling leaves the
exit status for `waitpid`. The final close releases the kernel handle.
`tests/pidfd.c` exercises these operations with a real child.
