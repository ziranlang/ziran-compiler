// Package os covers files, standard streams, arguments and the environment.
package os

import (
	"io"
	"sync/atomic"
	"syscall"
)

type file struct {
	pfd                             fileDescriptor
	dirinfo                         atomic.Pointer[dirInfo]
	name                            string
	appendMode, inRoot, nonBlocking bool
}

const (
	kindOpenFile = iota
	kindPipe
)

const DevNull = "/dev/null"
const supportsCloseOnExec = true

func newFile(fd int, name string, kind int, nonBlocking bool) *File {
	return &File{&file{pfd: fileDescriptor{fd}, name: name, nonBlocking: nonBlocking}}
}

var (
	Stdin  = newFile(0, "/dev/stdin", kindOpenFile, false)
	Stdout = newFile(1, "/dev/stdout", kindOpenFile, false)
	Stderr = newFile(2, "/dev/stderr", kindOpenFile, false)
	Args   = arguments()
)

func exit(code int)
func argument(i int) *string

func arguments() []string {
	var list []string
	for i := 0; ; i++ {
		s := argument(i)
		if s == nil {
			return list
		}
		list = append(list, *s)
	}
}

func (f *File) Name() string { return f.name }
func (f *File) Fd() uintptr {
	if f == nil {
		return ^uintptr(0)
	}
	return uintptr(f.pfd.fd)
}
func (f *File) Read(b []byte) (int, error) {
	if err := f.check("read"); err != nil {
		return 0, err
	}
	if len(b) == 0 {
		return 0, nil
	}
	n, err := syscall.Read(f.pfd.fd, b)
	if err != nil {
		return 0, &PathError{Op: "read", Path: f.name, Err: err}
	}
	if n == 0 {
		return 0, io.EOF
	}
	return n, nil
}
func (f *File) Write(b []byte) (int, error) {
	if err := f.check("write"); err != nil {
		return 0, err
	}
	done := 0
	for done < len(b) {
		n, err := syscall.Write(f.pfd.fd, b[done:])
		if err != nil {
			return done, &PathError{Op: "write", Path: f.name, Err: err}
		}
		if n == 0 {
			return done, io.ErrShortWrite
		}
		done += n
	}
	return done, nil
}
func (f *File) WriteString(s string) (int, error) { return f.Write([]byte(s)) }

func Exit(code int)                        { exit(code) }
func Getenv(name string) string            { s, _ := LookupEnv(name); return s }
func LookupEnv(name string) (string, bool) { return syscall.Getenv(name) }

func Environ() []string { return syscall.Environ() }
func Clearenv()         { syscall.Clearenv() }
func Setenv(key, value string) error {
	if err := syscall.Setenv(key, value); err != nil {
		return &SyscallError{"setenv", err}
	}
	return nil
}
func Unsetenv(key string) error { return syscall.Unsetenv(key) }

func hostname(b []byte) int

func Hostname() (string, error) {
	// Leave space for the terminating NUL even at the Linux name limit.
	var buf [256]byte
	if n := hostname(buf[:]); n < 0 {
		return "", NewSyscallError("gethostname", syscall.Errno(-n))
	}
	for i, c := range buf {
		if c == 0 {
			return string(buf[:i]), nil
		}
	}
	return "", NewSyscallError("gethostname", syscall.ENAMETOOLONG)
}
