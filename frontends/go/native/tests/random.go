package main

import (
	"bytes"
	"crypto/rand"
	randv2 "math/rand/v2"
)

func main() {
	var a, b [513]byte
	n, err := rand.Read(nil)
	println(n, err == nil)
	n, err = rand.Read(a[:])
	println(n, err == nil)
	n, err = rand.Read(b[:])
	println(n, err == nil, !bytes.Equal(a[:], b[:]))

	// Compare a seeded stream against Go through multiple refills and
	// a partial read. Keep the system entropy test above independent.
	var seed [32]byte
	for i := range seed {
		seed[i] = byte(i)
	}
	r := randv2.NewChaCha8(seed)
	for range 256 {
		println(r.Uint64())
	}
	n, err = r.Read(a[:])
	println(n, err == nil)
	for _, x := range a {
		println(x)
	}
}
