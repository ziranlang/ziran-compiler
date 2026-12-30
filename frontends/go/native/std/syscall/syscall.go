// Package syscall reaches the operating system through the C library.
package syscall

import "internal/oserror"

type Errno uintptr

func (e Errno) Error() string {
	if e < Errno(len(errorText)) && errorText[e] != "" {
		return errorText[e]
	}
	n, s := int(e), ""
	for ; n > 0; n /= 10 {
		s = string(rune('0'+n%10)) + s
	}
	return "errno " + s
}

func (e Errno) Is(target error) bool {
	switch target {
	case oserror.ErrPermission:
		return e == EACCES || e == EPERM
	case oserror.ErrExist:
		return e == EEXIST || e == ENOTEMPTY
	case oserror.ErrNotExist:
		return e == ENOENT
	}
	return false
}

func (e Errno) Temporary() bool { return e == EINTR || e == EMFILE || e == ENFILE || e.Timeout() }
func (e Errno) Timeout() bool   { return e == EAGAIN || e == ETIMEDOUT }

type Signal int

func (s Signal) Signal() {}
func (s Signal) String() string {
	switch s {
	case SIGINT:
		return "interrupt"
	case SIGTERM:
		return "terminated"
	case SIGHUP:
		return "hangup"
	case SIGKILL:
		return "killed"
	}
	return "signal"
}

// Each of these returns a negative error number on failure.
func getdents(fd int, b []byte) int
func open(path string, mode int, perm uint32) int
func read(fd int, b []byte) int
func write(fd int, b []byte) int
func closeFile(fd int) int
func syncFile(fd int) int
func seek(fd int, offset int64, whence int) int64
func environment(name string) *string

func check(n int) (int, error) {
	if n < 0 {
		return -1, Errno(-n)
	}
	return n, nil
}

func Open(path string, mode int, perm uint32) (int, error) {
	if containsByte(path, 0) {
		return -1, EINVAL
	}
	return check(open(path, mode, perm))
}
func Read(fd int, b []byte) (int, error)       { return check(read(fd, b)) }
func Write(fd int, b []byte) (int, error)      { return check(write(fd, b)) }
func ReadDirent(fd int, b []byte) (int, error) { return check(getdents(fd, b)) }
func Fsync(fd int) error                       { _, err := check(syncFile(fd)); return err }
func Close(fd int) error                       { _, err := check(closeFile(fd)); return err }
func Seek(fd int, offset int64, whence int) (int64, error) {
	n, err := check(int(seek(fd, offset, whence)))
	return int64(n), err
}

func Getenv(name string) (string, bool) {
	if containsByte(name, 0) {
		return "", false
	}
	if s := environment(name); s != nil {
		return *s, true
	}
	return "", false
}

func (iov *Iovec) SetLen(length int) { iov.Len = uint64(length) }

func accessAt(fd int, path string, mode uint32, flags int) int

func Faccessat(fd int, path string, mode uint32, flags int) error {
	if containsByte(path, 0) {
		return EINVAL
	}
	_, err := check(accessAt(fd, path, mode, flags))
	return err
}

func pread(fd int, b []byte, off int64) int
func Pread(fd int, b []byte, off int64) (int, error) { return check(pread(fd, b, off)) }

func unlinkAt(fd int, path string, flags int) int

func unlinkat(fd int, path string, flags int) error {
	if containsByte(path, 0) {
		return EINVAL
	}
	_, err := check(unlinkAt(fd, path, flags))
	return err
}

func Unlink(path string) error           { return Unlinkat(-100, path) }
func Unlinkat(fd int, path string) error { return unlinkat(fd, path, 0) }
func Rmdir(path string) error            { return unlinkat(-100, path, 0x200) }

func sendfile(out, in int, offset *int64, count int) int

func Sendfile(out, in int, offset *int64, count int) (int, error) {
	return check(sendfile(out, in, offset, count))
}

func splice(in int, from *int64, out int, to *int64, count, flags int) int

func Splice(in int, from *int64, out int, to *int64, count, flags int) (int64, error) {
	n, err := check(splice(in, from, out, to, count, flags))
	return int64(n), err
}
