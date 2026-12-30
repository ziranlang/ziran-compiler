package main

import (
	"errors"
	"io"
	"os"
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
}
