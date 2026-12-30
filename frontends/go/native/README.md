# Typed Go compiler

`gonative` compiles a Go program to one C99 file for Ziran's C99 path. Go's own
parser and type checker decide what the program means, so integer widths,
value copies, constants, generics and method sets follow the Go specification.
The [dynamic frontend](../parser.c) still handles `.go` sources in the SDK until
this one covers the same library checks.

```sh
go build -o gonative .
./gonative -root . -o app.c main.go      # or a package directory
/path/to/ziran run app.c
```

- `main.go` loads packages with `go list` and type-checks them. Go's standard
  library compiles from the source in the installed toolchain.
- `types.go`, `gen.go`, `stmt.go`, `expr.go` and `call.go` lower functions on
  demand from `main`. A construct without a lowering is an error only when the
  program can reach it.
- `json.go` emits typed `encoding/json` calls for plain records with string,
  integer, boolean and simple slice fields. Encoding uses Go's quoting and
  formatting. For a nil slice of records, `json.h` checks compact JSON with
  the exact field order and unescaped ASCII strings before allocating. Go's
  decoder handles other layouts, reused slices and error reporting.
- `runtime.h` has maps, strings, interfaces, panics, goroutines, channels and
  timers. Goroutines share one thread: ZX fibers in an image, `ucontext` in a
  host build. `netpoll.h` schedules descriptor waits alongside timers, wakes
  goroutines on close and tracks independent read and write deadlines.
- The Ed25519 verification code in `std/crypto/internal/fips140/edwards25519`
  uses the toolchain's point operations and scalar recoding. A new public
  point uses Go's single-use calculation. A second consecutive verification
  with the same point prepares a 40 KiB table of public multiples for reuse.
  Changing points discards the table. Signing and all key and signature
  validation still use the installed Go implementation.
- `std/` replaces the packages that depend on Go's own runtime, such as
  `runtime`, `sync`, `reflect`, `os` and `syscall`.

ZX uses a nonmoving mark-and-sweep heap on hosts that provide live roots.
The host C comparison builds do not collect. `os` covers standard streams,
arguments, the environment, file I/O, metadata and directory-relative operations.
`os.Root` uses the installed Go toolchain's path walker and the C99 descriptor
API. The ZX file space is memory-backed and local to the image. The `net` package
uses `getifaddrs` and `SIOCGIFMTU` to read addresses and look up interfaces by
name or index. The `syscall` package supports
Unix socket pairs, abstract listeners and datagrams, including nonblocking accept,
address queries, reads, writes, options and half-close. Direct `Syscall6` calls
with constant `SYS_RECVMMSG` and `SYS_SENDMMSG` support scatter/gather batches.
ZX rejects ancillary buffers and non-null receive timeouts with `ENOTSUP`.
Other raw traps and dynamic syscall numbers fail at compile time.
On Linux, `os.StartProcess`
uses `posix_spawn` with arguments, environment, working directory and descriptor
actions. `Process.Wait` returns the exit status and resource usage from `wait4`.
`os/signal` relays notifications through the goroutine scheduler. ZX observes
signals raised within the image. The embedding host owns external signals.
Non-nil `SysProcAttr` values are rejected with `ENOTSUP`. Reflection supports method expressions, bound methods, `Value.Call` and
`Value.CallSlice` using the same typed dispatch as ordinary Go closures.
`reflect.MakeFunc` creates callable closures for compiled signatures and
copies arguments into storage the callback can retain.
Internet sockets, finalizers and call stack information are missing.

```sh
../../../../../ziran run tests/poll_runtime.c  # descriptor and semaphore checks
python3 tests/check.py               # this folder's programs against Go
python3 tests/check.py --zx          # the same programs as ZX images
python3 tests/check.py --zx --collect # force early collections
python3 tests/check.py --go --part 0/8   # Go's own language tests
```

`tests/failing.txt` lists the Go language tests that do not pass yet. The check
fails when any other test fails.

## Library benchmarks

Run `python3 tests/benchmark.py` on Linux to compile `tests/library_speed.go`
with Go and with the typed frontend through a ZX image and a native build.
The driver alternates execution order, checks the printed results on every
run and reports the median of 11 runs. Each program times its best of five
iterations per workload. `--rounds N` changes the number of runs. A ZX/Go
ratio below one means less time in the ZX build. These measurements exclude
build and startup time. They cover individual operations, not server throughput.

`python3 tests/benchmark.py --ed25519` measures 64 signatures, 64 verifications
with one public key and 64 verifications with rotating keys separately. These
are steady-state times. Initial table setup is outside the best iteration.
