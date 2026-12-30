package syscall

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

func Getpid() int
func Getppid() int
func kill(pid int, sig Signal) int

func Kill(pid int, sig Signal) error {
	_, err := check(kill(pid, sig))
	return err
}

func (tv *Timeval) Nano() int64 { return tv.Sec*1e9 + tv.Usec*1e3 }

// Linux wait status stores either a signal in the low seven bits, an exit
// code in the next byte, or a stop marker with a signal in the next byte.
func (w WaitStatus) Exited() bool { return w&127 == 0 }
func (w WaitStatus) ExitStatus() int {
	if !w.Exited() {
		return -1
	}
	return int(w >> 8 & 255)
}
func (w WaitStatus) Signaled() bool { return w&127 != 0 && w&127 != 127 }
func (w WaitStatus) Signal() Signal {
	if !w.Signaled() {
		return -1
	}
	return Signal(w & 127)
}
func (w WaitStatus) Stopped() bool { return w&255 == 127 }
func (w WaitStatus) StopSignal() Signal {
	if !w.Stopped() {
		return -1
	}
	return Signal(w >> 8 & 255)
}
func (w WaitStatus) TrapCause() int {
	if w.StopSignal() != SIGTRAP {
		return -1
	}
	return int(w >> 16)
}
func (w WaitStatus) CoreDump() bool  { return w.Signaled() && w&128 != 0 }
func (w WaitStatus) Continued() bool { return w == 65535 }

// Descriptor operations use the command numbers of the C99 implementation.
const (
	F_GETFL      = 3
	F_SETFL      = 4
	F_SETPIPE_SZ = 1031
	F_GETPIPE_SZ = 1032
)

func fcntl(fd, op, arg int32) (int32, int32)

func SetNonblock(fd int, nonblocking bool) error {
	flags, errno := fcntl(int32(fd), F_GETFL, 0)
	if errno != 0 {
		return Errno(errno)
	}
	if (flags&O_NONBLOCK != 0) == nonblocking {
		return nil
	}
	_, errno = fcntl(int32(fd), F_SETFL, flags^O_NONBLOCK)
	if errno != 0 {
		return Errno(errno)
	}
	return nil
}

func pipe2(first, second *int32, flags int) int
func Pipe(p []int) error { return Pipe2(p, 0) }
func Pipe2(p []int, flags int) error {
	if len(p) != 2 {
		return EINVAL
	}
	var r, w int32
	if _, err := check(pipe2(&r, &w, flags)); err != nil {
		return err
	}
	p[0], p[1] = int(r), int(w)
	return nil
}

const WNOHANG = 1

func spawn(path string, argv []string, dir string, env []string, files []uintptr) int
func waitChild(pid int, status *int32, options int, usage *int64) int

func StartProcess(path string, argv []string, attr *ProcAttr) (int, uintptr, error) {
	if attr == nil {
		attr = &ProcAttr{}
	}
	if attr.Sys != nil {
		return 0, 0, ENOTSUP
	}
	if containsByte(path, 0) || containsByte(attr.Dir, 0) {
		return 0, 0, EINVAL
	}
	for _, arg := range argv {
		if containsByte(arg, 0) {
			return 0, 0, EINVAL
		}
	}
	for _, val := range attr.Env {
		if containsByte(val, 0) {
			return 0, 0, EINVAL
		}
	}
	pid, err := check(spawn(path, argv, attr.Dir, attr.Env, attr.Files))
	if err != nil {
		return 0, 0, err
	}
	return pid, 0, nil
}

func Wait4(pid int, status *WaitStatus, options int, usage *Rusage) (int, error) {
	var word int32
	var fields [18]int64
	var dst *int64
	if usage != nil {
		dst = &fields[0]
	}
	n, err := check(waitChild(pid, &word, options, dst))
	if status != nil {
		*status = WaitStatus(word)
	}
	if n > 0 && usage != nil {
		*usage = Rusage{
			Utime:  Timeval{Sec: fields[0], Usec: fields[1]},
			Stime:  Timeval{Sec: fields[2], Usec: fields[3]},
			Maxrss: fields[4], Ixrss: fields[5], Idrss: fields[6], Isrss: fields[7],
			Minflt: fields[8], Majflt: fields[9], Nswap: fields[10],
			Inblock: fields[11], Oublock: fields[12], Msgsnd: fields[13], Msgrcv: fields[14],
			Nsignals: fields[15], Nvcsw: fields[16], Nivcsw: fields[17],
		}
	}
	return n, err
}

func uname(buf *Utsname) int

func Uname(buf *Utsname) error {
	if buf == nil {
		return EFAULT
	}
	_, err := check(uname(buf))
	return err
}

func chdir(path string) int

func Chdir(path string) error {
	if containsByte(path, 0) {
		return EINVAL
	}
	_, err := check(chdir(path))
	return err
}

func cwd(b []byte) int

func Getcwd(b []byte) (int, error) {
	if len(b) == 0 {
		return -1, ERANGE
	}
	return check(cwd(b))
}
func Getwd() (string, error) {
	for size := 128; ; size *= 2 {
		b := make([]byte, size)
		n, err := Getcwd(b)
		if err == ERANGE {
			continue
		}
		if err != nil {
			return "", err
		}
		if n < 2 || b[0] != '/' {
			return "", ENOENT
		}
		return string(b[:n-1]), nil
	}
}
