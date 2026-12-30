package main

import (
	"bytes"
	"crypto/rand"
)

func main() {
	var a, b [513]byte
	n, err := rand.Read(nil)
	println(n, err == nil)
	n, err = rand.Read(a[:])
	println(n, err == nil)
	n, err = rand.Read(b[:])
	println(n, err == nil, !bytes.Equal(a[:], b[:]))
}
