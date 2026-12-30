// Package os covers files, standard streams, arguments and the environment.
package os

import (
	"errors"
	"io"
	"io/fs"
	"syscall"
)

var (
	ErrInvalid          = fs.ErrInvalid
	ErrPermission       = fs.ErrPermission
	ErrExist            = fs.ErrExist
	ErrNotExist         = fs.ErrNotExist
	ErrClosed           = fs.ErrClosed
	ErrDeadlineExceeded = errors.New("i/o timeout")
)

type (
	PathError = fs.PathError
	DirEntry  = fs.DirEntry
)

type file struct {
	fd                              int
	name                            string
	appendMode, inRoot, nonBlocking bool
}

const kindOpenFile = 0
const supportsCloseOnExec = true

func newFile(fd int, name string, kind int, nonBlocking bool) *File {
	return &File{&file{fd: fd, name: name, nonBlocking: nonBlocking}}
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
	return uintptr(f.fd)
}
func (f *File) Read(b []byte) (int, error) {
	if err := f.check("read"); err != nil {
		return 0, err
	}
	if len(b) == 0 {
		return 0, nil
	}
	n, err := syscall.Read(f.fd, b)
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
		n, err := syscall.Write(f.fd, b[done:])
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
func IsNotExist(err error) bool            { return errors.Is(err, ErrNotExist) }
func IsExist(err error) bool               { return errors.Is(err, ErrExist) }
func IsPermission(err error) bool          { return errors.Is(err, ErrPermission) }

func Environ() []string { return syscall.Environ() }
func Clearenv()         { syscall.Clearenv() }
func Setenv(key, value string) error {
	if err := syscall.Setenv(key, value); err != nil {
		return &SyscallError{"setenv", err}
	}
	return nil
}
func Unsetenv(key string) error { return syscall.Unsetenv(key) }

type SyscallError struct {
	Syscall string
	Err     error
}

func (e *SyscallError) Error() string { return e.Syscall + ": " + e.Err.Error() }
func (e *SyscallError) Unwrap() error { return e.Err }
func (e *SyscallError) Timeout() bool {
	t, ok := e.Err.(interface{ Timeout() bool })
	return ok && t.Timeout()
}
func NewSyscallError(name string, err error) error {
	if err == nil {
		return nil
	}
	return &SyscallError{name, err}
}

type Signal interface {
	String() string
	Signal()
}

var Interrupt Signal = syscall.SIGINT
var Kill Signal = syscall.SIGKILL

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
