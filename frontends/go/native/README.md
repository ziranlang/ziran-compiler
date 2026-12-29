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
- `runtime.h` has maps, strings, interfaces, panics, goroutines, channels and
  timers. Goroutines share one thread: ZX fibers in an image, `ucontext` in a
  host build.
- `std/` replaces the packages that depend on Go's own runtime, such as
  `runtime`, `sync`, `reflect`, `os` and `syscall`.

Memory is not reclaimed yet. `os` covers standard streams, arguments and the
environment. Networking, calls through reflection, finalizers and call stack
information are missing.

```sh
python3 tests/check.py               # this folder's programs against Go
python3 tests/check.py --zx          # the same programs as ZX images
python3 tests/check.py --go --part 0/8   # Go's own language tests
```

`tests/failing.txt` lists the Go language tests that do not pass yet. The check
fails when any other test fails.
