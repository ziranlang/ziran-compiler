// Package runtime has the parts of Go's runtime interface that compiled
// programs can use.
package runtime

const (
	GOOS     = "linux"
	GOARCH   = "zx"
	Compiler = "ziran"
)

type Error interface {
	error
	RuntimeError()
}

type Func struct{ name string }

func FuncForPC(pc uintptr) *Func { return nil }
func (f *Func) Name() string {
	if f == nil {
		return ""
	}
	return f.name
}

type Frame struct {
	PC       uintptr
	Func     *Func
	Function string
	File     string
	Line     int
	Entry    uintptr
}
type Frames struct{}

func (*Frames) Next() (Frame, bool)           { return Frame{}, false }
func CallersFrames(callers []uintptr) *Frames { return &Frames{} }
func Callers(skip int, pc []uintptr) int      { return 0 }
func Caller(int) (uintptr, string, int, bool) { return 0, "", 0, false }
func Stack(buf []byte, all bool) int          { return 0 }
func KeepAlive(any)                           {}
func SetFinalizer(obj any, finalizer any)     {}
func GOMAXPROCS(int) int                      { return 1 }
func NumCPU() int                             { return 1 }
func GC()
func Version() string { return "go1.27.4" }

// errorString is a failure that the language itself reports.
type errorString string

func (e errorString) RuntimeError() {}
func (e errorString) Error() string { return string(e) }

// Goexit runs the calling goroutine's deferred calls and ends that goroutine.
func Goexit()
func Gosched()
func NumGoroutine() int

func GOROOT() string                           { return "" }
func Breakpoint()                              {}
func LockOSThread()                            {}
func UnlockOSThread()                          {}
func (f *Func) FileLine(uintptr) (string, int) { return "", 0 }
func (f *Func) Entry() uintptr                 { return 0 }

type MemStats struct {
	Alloc, TotalAlloc, Sys, Lookups, Mallocs, Frees                    uint64
	HeapAlloc, HeapSys, HeapIdle, HeapInuse, HeapReleased, HeapObjects uint64
	StackInuse, StackSys, NextGC, LastGC, PauseTotalNs                 uint64
	NumGC, NumForcedGC                                                 uint32
}

// heap gives a number about the heap: 0 the bytes in use after the last
// collection and allocated since, 1 all bytes ever allocated, 2 the size of the
// heap, 3 the size that starts the next collection, 4 how many there were.
func heap(which int) uint64

func ReadMemStats(m *MemStats) {
	used, size := heap(0), heap(2)
	*m = MemStats{Alloc: used, HeapAlloc: used, HeapInuse: used, TotalAlloc: heap(1), Sys: size, HeapSys: size,
		HeapIdle: size - min(size, used), NextGC: heap(3), NumGC: uint32(heap(4))}
}

var MemProfileRate int

type Cleanup struct{ _ int }

func (c Cleanup) Stop() {}

// AddCleanup accepts work for collected memory, which nothing collects yet.
func AddCleanup[T, S any](p *T, f func(S), arg S) Cleanup { return Cleanup{} }
