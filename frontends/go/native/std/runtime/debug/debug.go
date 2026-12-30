package debug

import "runtime"

type Module struct {
	Path, Version, Sum string
	Replace            *Module
}
type BuildSetting struct{ Key, Value string }
type BuildInfo struct {
	GoVersion, Path string
	Main            Module
	Deps            []*Module
	Settings        []BuildSetting
}

func ReadBuildInfo() (*BuildInfo, bool) { return nil, false }

// SetGCPercent sets how much the heap may grow before the next collection.
func SetGCPercent(percent int) int
func SetMemoryLimit(int64) int64 { return 1<<63 - 1 }
func SetMaxStack(int) int        { return 1 << 30 }
func FreeOSMemory()              { runtime.GC() }
func Stack() []byte              { return nil }
func PrintStack()                {}
