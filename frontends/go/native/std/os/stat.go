package os

import (
	"errors"
	"internal/syscall/unix"
	"syscall"
)

var errPathEscapes = errors.New("path escapes from parent")

type LinkError struct {
	Op, Old, New string
	Err          error
}

func (e *LinkError) Error() string { return e.Op + " " + e.Old + " " + e.New + ": " + e.Err.Error() }

func (e *LinkError) Unwrap() error { return e.Err }

func ignoringEINTR(f func() error) error {
	for {
		if err := f(); err != syscall.EINTR {
			return err
		}
	}
}

func (f *File) wrapErr(op string, err error) error {
	if err == nil {
		return nil
	}
	return &PathError{Op: op, Path: f.name, Err: err}
}

func statNolog(name string) (FileInfo, error) { return pathStat(name, "stat", syscall.Stat) }

func lstatNolog(name string) (FileInfo, error) { return pathStat(name, "lstat", syscall.Lstat) }

func pathStat(name, op string, stat func(string, *syscall.Stat_t) error) (FileInfo, error) {
	var fs fileStat
	if err := ignoringEINTR(func() error { return stat(name, &fs.sys) }); err != nil {
		return nil, &PathError{Op: op, Path: name, Err: err}
	}
	fillFileStatFromSys(&fs, name)
	return &fs, nil
}

func (f *File) Stat() (FileInfo, error) {
	if err := f.check("stat"); err != nil {
		return nil, err
	}
	var fs fileStat
	if err := ignoringEINTR(func() error { return syscall.Fstat(f.pfd.fd, &fs.sys) }); err != nil {
		return nil, f.wrapErr("stat", err)
	}
	fillFileStatFromSys(&fs, f.name)
	return &fs, nil
}

func Mkdir(name string, perm FileMode) error {
	if err := mkdirat(unix.AT_FDCWD, name, perm); err != nil {
		return &PathError{Op: "mkdir", Path: name, Err: err}
	}
	return nil
}

func Remove(name string) error {
	if err := removeat(unix.AT_FDCWD, name); err != nil {
		return &PathError{Op: "remove", Path: name, Err: err}
	}
	return nil
}

func Rename(old, name string) error {
	if err := renameat(unix.AT_FDCWD, old, unix.AT_FDCWD, name); err != nil {
		return &LinkError{"rename", old, name, err}
	}
	return nil
}

func Symlink(old, name string) error {
	if err := symlinkat(old, unix.AT_FDCWD, name); err != nil {
		return &LinkError{"symlink", old, name, err}
	}
	return nil
}

func TempDir() string {
	if s := Getenv("TMPDIR"); s != "" {
		return s
	}
	return "/tmp"
}

func Link(old, name string) error {
	if err := linkat(unix.AT_FDCWD, old, unix.AT_FDCWD, name); err != nil {
		return &LinkError{"link", old, name, err}
	}
	return nil
}

func Chmod(name string, mode FileMode) error {
	if err := ignoringEINTR(func() error { return unix.Fchmodat(unix.AT_FDCWD, name, syscallMode(mode), 0) }); err != nil {
		return &PathError{Op: "chmod", Path: name, Err: err}
	}
	return nil
}

// The C99 descriptor carries all the state needed by openRootNolog.
func open(name string, flags int, mode uint32) (int, struct{}, error) {
	fd, err := syscall.Open(name, flags, mode)
	return fd, struct{}{}, err
}

func Readlink(name string) (string, error) {
	target, err := readlinkat(unix.AT_FDCWD, name)
	if err != nil {
		return "", &PathError{Op: "readlink", Path: name, Err: err}
	}
	return target, nil
}
