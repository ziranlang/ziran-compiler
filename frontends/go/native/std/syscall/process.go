package syscall

// Linux process attributes shared with packages such as x/sys/unix.
type Credential struct {
	Uid         uint32
	Gid         uint32
	Groups      []uint32
	NoSetGroups bool
}

type SysProcIDMap struct {
	ContainerID int
	HostID      int
	Size        int
}

type SysProcAttr struct {
	Chroot                     string
	Credential                 *Credential
	Ptrace                     bool
	Setsid                     bool
	Setpgid                    bool
	Setctty                    bool
	Noctty                     bool
	Ctty                       int
	Foreground                 bool
	Pgid                       int
	Pdeathsig                  Signal
	Cloneflags                 uintptr
	Unshareflags               uintptr
	UidMappings                []SysProcIDMap
	GidMappings                []SysProcIDMap
	GidMappingsEnableSetgroups bool
	AmbientCaps                []uintptr
	UseCgroupFD                bool
	CgroupFD                   int
	PidFD                      *int
}

type ProcAttr struct {
	Dir   string
	Env   []string
	Files []uintptr
	Sys   *SysProcAttr
}

type Rlimit struct{ Cur, Max uint64 }

func Getpagesize() int
func setenv(key, value string) int
func unsetenv(key string) int
func Clearenv()
func entry(i int) *string

func containsByte(s string, c byte) bool {
	for i := 0; i < len(s); i++ {
		if s[i] == c {
			return true
		}
	}
	return false
}

func Setenv(key, value string) error {
	if key == "" || containsByte(key, '=') || containsByte(key, 0) || containsByte(value, 0) {
		return EINVAL
	}
	_, err := check(setenv(key, value))
	return err
}

func Unsetenv(key string) error {
	if key == "" || containsByte(key, '=') || containsByte(key, 0) {
		return nil
	}
	_, err := check(unsetenv(key))
	return err
}

func Environ() []string {
	var result []string
	for i := 0; ; i++ {
		item := entry(i)
		if item == nil {
			return result
		}
		result = append(result, *item)
	}
}
