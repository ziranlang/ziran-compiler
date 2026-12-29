package sysrand

// fill asks the operating system for random bytes.
func fill(b []byte) bool

func Read(b []byte) {
	if !fill(b) {
		panic("crypto/rand: failed to read random data")
	}
}
