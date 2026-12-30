package unix

import (
	"internal/bytealg"
	"syscall"
)

func openAt(fd int, name string, flags int, perm uint32) int
func readlinkAt(fd int, name string, buf []byte) int
func mkdirAt(fd int, name string, perm uint32) int
func chmodAt(fd int, name string, mode uint32, flags int) int
func unlinkAt(fd int, name string, flags int) int
func renameAt(from int, old string, to int, name string) int
func linkAt(from int, old string, to int, name string, flags int) int
func symlinkAt(target string, fd int, name string) int

func invalid(name string) bool { return bytealg.IndexByteString(name, 0) >= 0 }

func result(n int) (int, error) {
	if n < 0 {
		return -1, syscall.Errno(-n)
	}
	return n, nil
}

func status(n int) error { _, err := result(n); return err }

func Openat(fd int, name string, flags int, perm uint32) (int, error) {
	if invalid(name) {
		return -1, syscall.EINVAL
	}
	return result(openAt(fd, name, flags, perm))
}

func Readlinkat(fd int, name string, b []byte) (int, error) {
	if invalid(name) {
		return -1, syscall.EINVAL
	}
	return result(readlinkAt(fd, name, b))
}

func Mkdirat(fd int, name string, perm uint32) error {
	if invalid(name) {
		return syscall.EINVAL
	}
	return status(mkdirAt(fd, name, perm))
}

func Fchmodat(fd int, name string, mode uint32, flags int) error {
	if invalid(name) {
		return syscall.EINVAL
	}
	return status(chmodAt(fd, name, mode, flags))
}

func Unlinkat(fd int, name string, flags int) error {
	if invalid(name) {
		return syscall.EINVAL
	}
	return status(unlinkAt(fd, name, flags))
}

func Renameat(from int, old string, to int, name string) error {
	if invalid(old) || invalid(name) {
		return syscall.EINVAL
	}
	return status(renameAt(from, old, to, name))
}

func Linkat(from int, old string, to int, name string, flags int) error {
	if invalid(old) || invalid(name) {
		return syscall.EINVAL
	}
	return status(linkAt(from, old, to, name, flags))
}

func Symlinkat(target string, fd int, name string) error {
	if invalid(target) || invalid(name) {
		return syscall.EINVAL
	}
	return status(symlinkAt(target, fd, name))
}
