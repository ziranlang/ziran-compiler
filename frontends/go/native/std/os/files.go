package os

import (
	"errors"
	"io"
	"io/fs"
	"slices"
	"syscall"
)

const (
	O_RDONLY = syscall.O_RDONLY
	O_WRONLY = syscall.O_WRONLY
	O_RDWR   = syscall.O_RDWR
	O_APPEND = syscall.O_APPEND
	O_CREATE = syscall.O_CREAT
	O_EXCL   = syscall.O_EXCL
	O_SYNC   = syscall.O_SYNC
	O_TRUNC  = syscall.O_TRUNC
)

func Open(name string) (*File, error) { return OpenFile(name, O_RDONLY, 0) }

func Create(name string) (*File, error) { return OpenFile(name, O_RDWR|O_CREATE|O_TRUNC, 0666) }

func syscallMode(perm FileMode) uint32 {
	mode := uint32(perm.Perm())
	if perm&fs.ModeSetuid != 0 {
		mode |= syscall.S_ISUID
	}
	if perm&fs.ModeSetgid != 0 {
		mode |= syscall.S_ISGID
	}
	if perm&fs.ModeSticky != 0 {
		mode |= syscall.S_ISVTX
	}
	return mode
}

func OpenFile(name string, flags int, perm FileMode) (*File, error) {
	for {
		fd, err := syscall.Open(name, flags, syscallMode(perm))
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return nil, &PathError{Op: "open", Path: name, Err: err}
		}
		f := newFile(fd, name, kindOpenFile, flags&syscall.O_NONBLOCK != 0)
		f.appendMode = flags&O_APPEND != 0
		return f, nil
	}
}

func (f *File) check(op string) error {
	if f == nil {
		return ErrInvalid
	}
	if f.pfd.fd < 0 {
		return &PathError{Op: op, Path: f.name, Err: ErrClosed}
	}
	return nil
}

func (f *File) Close() error {
	if err := f.check("close"); err != nil {
		return err
	}
	f.resetDir()
	fd := f.pfd.fd
	f.pfd.fd = -1
	if err := syscall.Close(fd); err != nil {
		return &PathError{Op: "close", Path: f.name, Err: err}
	}
	return nil
}

func (f *File) Seek(offset int64, whence int) (int64, error) {
	if err := f.check("seek"); err != nil {
		return 0, err
	}
	f.resetDir()
	n, err := syscall.Seek(f.pfd.fd, offset, whence)
	if err != nil {
		return 0, &PathError{Op: "seek", Path: f.name, Err: err}
	}
	return n, nil
}

func (f *File) Sync() error {
	if err := f.check("sync"); err != nil {
		return err
	}
	if err := syscall.Fsync(f.pfd.fd); err != nil {
		return &PathError{Op: "sync", Path: f.name, Err: err}
	}
	return nil
}

func ReadFile(name string) ([]byte, error) {
	f, err := Open(name)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	return readFileContents(statOrZero(f), f.Read)
}

func statOrZero(f *File) int64 {
	if info, err := f.Stat(); err == nil {
		return info.Size()
	}
	return 0
}

// Reserve one extra byte for the final EOF check. A size of zero is common
// for streams, which can still return several buffers of data.
func readFileContents(size int64, read func([]byte) (int, error)) ([]byte, error) {
	const block = 512
	data := make([]byte, 0, max(block, int(size)+1))
	for {
		n, err := read(data[len(data):cap(data)])
		data = data[:len(data)+n]
		if err == io.EOF {
			return data, nil
		}
		if err != nil {
			return data, err
		}
		if len(data) == cap(data) || size == 0 {
			data = slices.Grow(data, block)
		}
	}
}

func WriteFile(name string, data []byte, perm FileMode) error {
	f, err := OpenFile(name, O_WRONLY|O_CREATE|O_TRUNC, perm)
	if err != nil {
		return err
	}
	_, err = f.Write(data)
	closeErr := f.Close()
	if err != nil {
		return err
	}
	return closeErr
}

// ReadAt never changes the descriptor's sequential read position.
func (f *File) ReadAt(b []byte, off int64) (int, error) {
	if err := f.check("read"); err != nil {
		return 0, err
	}
	if off < 0 {
		return 0, &PathError{Op: "readat", Path: f.name, Err: errors.New("negative offset")}
	}
	n := 0
	for n < len(b) {
		count, err := syscall.Pread(f.pfd.fd, b[n:], off+int64(n))
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return n, &PathError{Op: "read", Path: f.name, Err: err}
		}
		if count == 0 {
			return n, io.EOF
		}
		n += count
	}
	return n, nil
}
