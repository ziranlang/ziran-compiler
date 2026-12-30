package sysrand

// fill asks the operating system for random bytes.
func fill(b []byte) bool
func fatal(message string)

func Read(b []byte) {
	if !fill(b) {
		fatal("crypto/rand: failed to read random data")
	}
}
