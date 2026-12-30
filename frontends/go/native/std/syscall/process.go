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
