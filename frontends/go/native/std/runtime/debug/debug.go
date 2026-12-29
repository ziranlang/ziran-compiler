package debug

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
func SetGCPercent(int) int              { return 100 }
func SetMemoryLimit(int64) int64        { return 1<<63 - 1 }
func SetMaxStack(int) int               { return 1 << 30 }
func FreeOSMemory()                     {}
func Stack() []byte                     { return nil }
func PrintStack()                       {}
