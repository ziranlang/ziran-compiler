package main

import (
	"errors"
	"io"
	"os"
	"syscall"
)

func main() {
	const name = "round-trip.bin"
	f, err := os.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_RDWR, 0600)
	if err != nil {
		panic(err)
	}
	n, err := f.WriteString("a\x00bcd")
	println(n, err == nil, f.Sync() == nil)
	at, err := f.Seek(-3, io.SeekEnd)
	println(at, err == nil)
	b := make([]byte, 8)
	n, err = f.Read(b)
	println(n, string(b[:n]), err == nil)
	n, err = f.Read(b)
	println(n, err == io.EOF)
	println(f.Close() == nil)
	_, err = f.Read(b)
	println(errors.Is(err, os.ErrClosed), errors.Is(f.Close(), os.ErrClosed))
	_, err = os.OpenFile(name, os.O_CREATE|os.O_EXCL|os.O_RDWR, 0600)
	println(os.IsExist(err))
	println(os.WriteFile(name, []byte("tiny"), 0600) == nil)
	data, err := os.ReadFile(name)
	println(string(data), err == nil)
	_, err = os.Open(name + "\x00suffix")
	println(err != nil)
	_, err = os.Open("no-such-file")
	println(os.IsNotExist(err))
	volume(name)
	roots()
}

func must(err error) {
	if err != nil {
		panic(err)
	}
}

func roots() {
	must(os.MkdirAll("base/sub", 0700))
	r, err := os.OpenRoot("base")
	must(err)
	must(r.Mkdir("data", 0700))
	must(r.WriteFile("sub/a", []byte("payload"), 0600))
	f, err := r.Open("sub/a")
	must(err)
	info, err := f.Stat()
	must(err)
	println(info.Name(), info.Size(), info.Mode().IsRegular(), info.Mode().Perm(), info.ModTime().IsZero())
	must(r.Symlink("../sub/a", "data/link"))
	a, err := r.Lstat("data/link")
	must(err)
	b, err := r.Stat("data/link")
	must(err)
	println(a.Mode()&os.ModeSymlink != 0, os.SameFile(info, a), os.SameFile(info, b))
	content, err := r.ReadFile("data/link")
	must(err)
	println(string(content))
	must(r.Symlink("..", "out"))
	must(r.Symlink("loop", "loop"))
	for _, path := range []string{"../round-trip.bin", "/round-trip.bin", "sub/../../round-trip.bin", "out/round-trip.bin", "loop", "sub/a/", "sub/a\x00hide"} {
		_, err := r.Open(path)
		println(err != nil)
	}
	println(r.WriteFile("out/round-trip.bin", []byte("bad"), 0600) != nil)
	child, err := r.OpenRoot("sub")
	must(err)
	must(r.Rename("sub", "moved"))
	c, err := child.Stat("a")
	must(err)
	println(os.SameFile(info, c))
	must(child.Close())
	_, err = child.Open("a")
	println(errors.Is(err, os.ErrClosed))
	must(r.Link("moved/a", "data/hard"))
	must(r.Remove("moved/a"))
	must(f.Close())
	data, err := os.ReadFile("base/data/hard")
	must(err)
	println(string(data))
	data, err = os.ReadFile("round-trip.bin")
	must(err)
	println(string(data))
	must(r.Close())
	tmp, err := os.CreateTemp("base", "new-*.tmp")
	must(err)
	must(tmp.Close())
	must(os.Chmod(tmp.Name(), 0600))
	must(os.Link(tmp.Name(), "base/ref"))
	must(os.Rename("base/ref", "base/second"))
	must(os.Remove(tmp.Name()))
	st, err := os.Lstat("base/second")
	must(err)
	println(st.Mode().Perm(), st.Size())
}

func volume(name string) {
	a, err := os.Open(name)
	must(err)
	defer a.Close()
	b, err := os.Open(name)
	must(err)
	defer b.Close()
	var path, descriptor syscall.Statfs_t
	must(syscall.Statfs(name, &path))
	must(syscall.Fstatfs(int(a.Fd()), &descriptor))
	println(path.Blocks > 0, path.Bsize > 0, path.Bavail <= path.Bfree, path.Bfree <= path.Blocks, path.Fsid == descriptor.Fsid, path.Bsize == descriptor.Bsize)
	println(os.IsNotExist(syscall.Statfs("missing", &path)), syscall.Statfs(name+"\x00x", &path) == syscall.EINVAL)
	const lock = syscall.LOCK_EX | syscall.LOCK_NB
	must(syscall.Flock(int(a.Fd()), lock))
	println(syscall.Flock(int(b.Fd()), lock) == syscall.EWOULDBLOCK)
	must(syscall.Flock(int(a.Fd()), syscall.LOCK_UN))
	must(syscall.Flock(int(b.Fd()), lock))
}
